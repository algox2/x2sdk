// Copyright (C) 2024,2026 AlgoX2 Corp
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
// Target: x2read (exe) -- X2 - Read client
// Exceptions: yes
// Source: cpp/x2read/x2read.cpp
//
// lib_x2cli holds most of the protocol and transport.  x2read owns cmdline handling,
// stream open and fetch orchestration, and per-record formatting.  A key address is
// read by lib_x2cli's read (ReadOpenList), which x2read hears through h_msg.  Requests
// go out through out_WriteReserve, which grows the out buffer instead of dropping a
// message.

#include "include/algo.h"
#include "include/lib_otlp.h"
#include "include/x2read.h"
#include "include/gen/x2db_gen.h"
#include "include/gen/x2db_gen.inl.h"
#include "include/lib_x2cli.h"
#include <sys/wait.h>

// -format:cut: print each x2.Cutcomp component of a KV map record's value as its tuple.
// The printer hands this every byte field; only the data holds components.
void x2read::Print_Cut(algo::MsgFmt &fmt) {
    if (fmt.convert_field == "data") {
        algo::memptr buf = strptr_ToMemptr(fmt.convert_val);
        algo::aryptr<x2::Cutcomp> comp((x2::Cutcomp*)buf.elems, i32(buf.n_elems / sizeof(x2::Cutcomp)));
        tempstr out;
        ind_beg_aryptr(x2::Cutcomp, c, comp) {
            out << (ch_N(out) ? "; " : "") << c;
        }ind_end;
        fmt.convert_val = out;
    }
}

// Return the request id of x2read's next request, from the library's count of the app's
// ids (lib_x2cli::NextAppRequestId), which the library's reads draw from too, so no two
// requests of the process share an id.
x2::RequestId x2read::NextRequestId() {
    return lib_x2cli::NextAppRequestId();
}

// Dispatch MSG to the x2read.In table, which routes it to x2read's own inbound handlers; CTX is
// unused.  lib_x2cli calls this h_msg hook, which Main sets, after its own dispatch.
// Under -v trace each protocol message to stderr, so stdout carries only records.
static void MsgCb(int& /*ctx*/, ams::MsgHeader &msg) {
    if (algo_lib::_db.cmdline.verbose && !x2::Txnmsg_Castdown(msg)) {
        verblog("in "<<msg);
    }
    x2read::In_DispatchVoid(msg);
}

// h_auth_ok hook: state the session's settings, then open the streams on the first login.
// The library owns an open from the moment it is made and re-sends it after a lost
// connection, and asks a key read's lost query again, so a later login re-states only
// in-order delivery, the watch rate, a watch and a flush that was out.
static void AuthOkCb() {
    // A direct read has no cross-stream merge, so -inorder is refused; a watch and a metric
    // feed do not ride the direct path.
    bool direct = lib_x2cli::_db.cur_conn && lib_x2cli::DirreadQ(*lib_x2cli::_db.cur_conn);
    vrfy(!(direct && x2read::_db.cmdline.inorder), "x2read: -inorder is not supported on a native-api direct read");
    if (!direct) {
        x2read::SendInorder();
    }
    x2read::SendWatchRate();
    // a pinned connection's login carries no flush; the main one's carries those it lost
    bool main = lib_x2cli::_db.c_main && lib_x2cli::_db.c_main->p_conn == lib_x2cli::_db.cur_conn;
    if (main) {
        x2read::FlushResend();
    }
    if (x2read::_db.cmdline.watch.value == x2_Watchtype_metric) {
        // the library sends the metric subscription on the session of each
        // node's holder (lib_x2cli::SubscribeMetric)
    } else if (x2read::_db.cmdline.watch.value != 0) {
        x2read::SendWatch();
    } else if (!lib_x2cli::OpenHeldQ() && x2read::zd_openreq_EmptyQ()) {
        // the first login sends the opens; a flush that waits holds no open, and is sent again above
        x2read::SendOpenStream();
    }
}

// Tell the gateway the rate this session paces its watches at: -rate reports a second on
// each.  Sent once per connection, before any watch.
void x2read::SendWatchRate() {
    x2::UGSetWatchRateMsg &msg = *UGSetWatchRateMsg_FmtByteAry(_db.msgbuf, _db.cmdline.rate);
    verblog("out "<<msg);
    out_WriteReserve(*lib_x2cli::_db.cur_conn,_db.msgbuf.ary_elems,_db.msgbuf.ary_n);
    lib_x2cli::ConnRoomSync(*lib_x2cli::_db.cur_conn);
}

// TRUE when RANGE is one a watch arg may carry: no left endpoint, and a right endpoint of
// eof or inf.  `..eof` ends the read after the snapshot and `..` keeps it watching.
static bool WatchRangeQ(x2::Msgrange &range) {
    bool open_beg = range.beg.symbol == x2_Seqexpr_symbol_open && range.beg.off == 0;
    bool end_eof = range.end.symbol == x2_Seqexpr_symbol_eof && range.end.off == 0;
    bool end_inf = range.end.symbol == x2_Seqexpr_symbol_inf;
    return open_beg && !range.single && (end_eof || end_inf);
}

// Add each stream arg to the session's watch of kind -watch, under one request id.  An eof
// or member watch arg is a path covering every stream under it; an ssim watch arg is a key
// address stream[prefix] covering the rows whose key starts with the prefix.  No stream is
// opened and no record fetched, so the call goes out as soon as the connection authenticates.
void x2read::SendWatch() {
    x2::RequestId request_id = NextRequestId();
    ind_beg(command::x2read_stream_curs, raw, _db.cmdline) {
        algo::tempstr name, rangestr;
        x2::Keyspec keyspec;
        bool ok = lib_x2prot::SplitKeyAddr(raw, name, rangestr, keyspec);
        vrfy(ok && !keyspec.keyed, tempstr() << "x2read.bad_watch" << Keyval("arg", raw)
             << Keyval("comment", "an eof or member watch names a path"));
        x2::Msgrange range;
        vrfy(lib_x2prot::Msgrange_ParseStr(rangestr, range) && (rangestr == "" || WatchRangeQ(range)), tempstr() << "x2read.bad_range" << Keyval("arg", raw)
             << Keyval("comment", "a watch takes @..eof, to end after the snapshot, or @.., to keep watching"));
        // the address the watch is added under, the arg without its range; the end report names
        // it, so an arg the gateway never answers is the row still unended
        x2read::FWatchend &watchend = x2read::watchend_Alloc();
        watchend.path << lib_x2prot::KeyAddrStr(name, keyspec);
        watchend.bounded = rangestr != "" && !range.follow;
        x2::UGWatchMsg &msg = *UGWatchMsg_FmtByteAry(_db.msgbuf, request_id, x2::Watchverb(x2_Watchverb_add), _db.cmdline.watch, u8(_db.cmdline.acklevel), algo::strptr(watchend.path));
        verblog("out "<<msg);
        out_WriteReserve(*lib_x2cli::_db.cur_conn,_db.msgbuf.ary_elems,_db.msgbuf.ary_n);
        lib_x2cli::ConnRoomSync(*lib_x2cli::_db.cur_conn);
    }ind_end;
}

// TRUE when every prefix of the watch ends at eof and has reported its snapshot complete.
// A prefix that follows keeps the read open.
static bool WatchDoneQ() {
    bool ret = true;
    ind_beg(x2read::_db_watchend_curs, watchend, x2read::_db) {
        ret = ret && watchend.bounded && watchend.ended;
    }ind_end;
    return ret;
}

// Send under OPENREQ's request id the flush its history read waits for, with -flush.  The
// key of /sys/metric is <x2node>/<metric>, so the call asks the monitor of that node to
// publish the metric's bars that no block carries yet, and the end of the flush opens the
// read (In_GUEndRequestMsg).  A refused flush ends too, and the read then answers what the
// stream already holds.
static void SendFlush(x2read::FOpenreq &openreq) {
    x2::UGFlushMetricMsg &msg = *x2read::UGFlushMetricMsg_FmtByteAry(x2read::_db.msgbuf, openreq.request_id, algo::Pathcomp(openreq.keyspec.beg, "/LL"), algo::Pathcomp(openreq.keyspec.beg, "/LR"));
    verblog("out "<<msg);
    out_WriteReserve(*lib_x2cli::_db.cur_conn, x2read::_db.msgbuf.ary_elems, x2read::_db.msgbuf.ary_n);
    lib_x2cli::ConnRoomSync(*lib_x2cli::_db.cur_conn);
}

// Send again, under a new request id, each flush that a lost connection took with it, so
// the history read waiting for it does not wait for good.
void x2read::FlushResend() {
    ind_beg(x2read::_db_zd_openreq_curs, openreq, x2read::_db) {
        if (openreq.keyspec.keyed && !openreq.p_read) {
            x2read::ind_openreq_Remove(openreq);
            openreq.request_id = x2read::NextRequestId();
            vrfy(x2read::ind_openreq_InsertMaybe(openreq), algo_lib::_db.errtext);
            SendFlush(openreq);
        }
    }ind_end;
}

// Open the library's read of the key addresses SPECS for OPENREQ (lib_x2cli::ReadOpenList),
// which x2read hears through h_msg: its open's answers, each record and miss, and one end
// under the read's open_req, which OPENREQ then takes as its request id.
static void OpenKeyRead(x2read::FOpenreq &openreq, algo::aryptr<algo::cstring> specs) {
    lib_x2cli::FRead &read = lib_x2cli::ReadOpenList(specs, u8(x2read::_db.cmdline.acklevel), true);
    x2read::ind_openreq_Remove(openreq);
    openreq.request_id = read.open_req;
    openreq.p_read = &read;
    vrfy(x2read::ind_openreq_InsertMaybe(openreq), algo_lib::_db.errtext);
    verblog("out keyread" << Keyval("request_id", openreq.request_id) << Keyval("addr", specs[0]) << Keyval("naddr", specs.n_elems));
}

// -----------------------------------------------------------------------------

// Send the open for OPENREQ, naming stream NAME.  The caller allocated the request and
// filled in its range; this registers it so the ack finds it, and sends it.
static void SendOpenreq(x2read::FOpenreq &openreq, algo::strptr name) {
    vrfy(x2read::openreq_XrefMaybe(openreq), algo_lib::_db.errtext);
    verblog("out open" << Keyval("request_id", openreq.request_id) << Keyval("name", name));
    x2::Openmode mode(x2read::_db.cmdline.parent ? x2_Openmode_parent : x2_Openmode_read);
    lib_x2cli::OpenStream(openreq.request_id, mode, 'A', name);
}


// Build or refresh the fetch the open OPENREQ answered with MSG: resolve the open's range
// against the answer's positions, and record a keyed spec's key on the stream's one fetch.
static void OpenAnswer(x2read::FOpenreq &openreq, x2::GUOpenStreamResponseMsg &msg) {
    // Resolve the range against the open-ack's eof and start.  A spec naming a reference
    // (`/cut/x/cut^`) has no left endpoint, and beg_seq is the checkpoint's component.
    // An ack marked single answers one message, so an address with no `..` settles both ends.
    i64 beg_seq = 0, end_seq = 0;
    lib_x2prot::Msgrange_Resolve(openreq.range, msg.end_seq, msg.beg_seq, beg_seq, end_seq);
    if (msg.single) {
        beg_seq = i64(msg.beg_seq);
        end_seq = beg_seq + 1;
    }

    // A repeated stream_id or the library's re-send of an open finds an existing FFetch.
    // Reuse it and refresh end_seq against the eof, leaving its state so inprogress is not rewound.
    x2read::FFetch *fetch = x2read::ind_fetch_Find(msg.stream_id);
    // a key read is the library's and ends with its one end, never by a position
    bool keyread = openreq.p_read != NULL;
    if (keyread) {
        beg_seq = 0;
        end_seq = INT64_MAX;
    }
    if (fetch != NULL) {
        fetch->end_seq = end_seq;
    } else {
        x2read::FFetch &newfetch = x2read::fetch_Alloc();
        newfetch.name = name_Getary(msg);
        newfetch.stream_id = msg.stream_id;
        newfetch.beg_seq = beg_seq;
        newfetch.end_seq = end_seq;
        newfetch.state = x2read::FetchState(keyread ? x2read_FetchState_inprogress : x2read_FetchState_opened);
        newfetch.keyread = keyread;
        newfetch.request_id = keyread ? openreq.request_id : x2::RequestId();
        if (x2read::fetch_XrefMaybe(newfetch)) {
            fetch = &newfetch;
        } else {
            x2read::fetch_Delete(newfetch);
        }
    }
    // a key read of anything but plain keys prints its records as rows (In_Txnmsg)
    if (fetch != NULL && keyread && !lib_x2cli::KeyPlainQ(openreq.keyspec)) {
        fetch->keyspec = openreq.keyspec;
    }
}

// A stream's open answered.  The per-open record found by the answer MSG's request id
// holds the parsed @-suffix range, and stays alive until the open's end-of-request because
// one open can match several streams.  An answer with no record is the library re-opening
// a stream this reader holds, which carries the read on itself, a key read's lost query
// included.
void x2read::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    if (x2read::FOpenreq *openreq = ind_openreq_Find(msg.request_id)) {
        OpenAnswer(*openreq, msg);
    }
}

void x2read::FetchSuspend(bool suspend) {
    x2::UGFetchSuspendMsg &msg = *x2read::UGFetchSuspendMsg_FmtByteAry(_db.msgbuf,suspend);
    out_WriteReserve(*lib_x2cli::_db.cur_conn,_db.msgbuf.ary_elems,_db.msgbuf.ary_n);
    lib_x2cli::ConnRoomSync(*lib_x2cli::_db.cur_conn);
    verblog("out "<<msg);
}

// Return this process's prmon ring for test flag FLAG.  x2read publishes no metrics, so the
// ring opens here (InitMetric); a node with no monitor has none, and the flag refuses to run.
static lib_ams::FShm &TestPrmonRing(algo::strptr flag) {
    lib_ams::InitMetric();
    lib_ams::FShm *ret = lib_ams::_db.c_shm_prmon;
    vrfy(ret, tempstr() << "x2read.test_noprmon" << Keyval("flag", flag)
         << Keyval("comment", "the flag needs a node with a monitor"));
    return *ret;
}

// Define on PRMON the status metric <owner>.proc.vmrss_bytes that x2mon samples for this
// process.  x2mon refuses the definition and counts it (n_userproc_badmsg), so a test also
// reads the count as the mark that x2mon read every message written before it.
static void ForgeStatusDef(lib_ams::FShm &prmon) {
    tempstr name = tempstr() << lib_ams::MetricOwner() << ".proc.vmrss_bytes";
    (void)lib_ams::DefMetricMsg_FmtShm(prmon, x2::MetricId(lib_ams::_db.proc_id, 0xfffffff0), x2::MetricType()
                                       , x2::Unit(), x2::MetricSource(), false, name, "");
}

// -test_prmon:def|pub writes metric messages on this userproc's prmon ring at startup, for the
// step metric.func/userprocslotmetric.  Both name metric index 0xfffffff1 of this process's proc id.
//   def  define gauge <owner>.slottest and sample it at 1;
//   pub  sample it at 777 without a definition, then write the refused status definition
//        (ForgeStatusDef) behind it.
// A userproc that takes over the slot of one that ran def shares its proc id, so its pub names
// the earlier holder's metric.
static void TestPrmon(algo::strptr mode) {
    vrfy(mode == "def" || mode == "pub", tempstr() << "x2read.bad_test_prmon" << Keyval("mode", mode)
         << Keyval("comment", "give -test_prmon:def or -test_prmon:pub"));
    lib_ams::FShm &prmon = TestPrmonRing("-test_prmon");
    x2::MetricId id(lib_ams::_db.proc_id, 0xfffffff1);
    if (mode == "def") {
        tempstr name = tempstr() << lib_ams::MetricOwner() << ".slottest";
        (void)lib_ams::DefMetricMsg_FmtShm(prmon, id, x2::MetricType(x2_MetricType_gauge), x2::Unit()
                                           , x2::MetricSource(), false, name, "");
        (void)lib_ams::PubMetricMsg_FmtShm(prmon, id, algo::CurrUnTime(), 1, 1);
    } else {
        (void)lib_ams::PubMetricMsg_FmtShm(prmon, id, algo::CurrUnTime(), 777, 777);
        ForgeStatusDef(prmon);
    }
}

// Body of the -test_race toggler, a child process forked by TestRace that shares LANE's mapping:
// until its parent exits, follow LANE's messages to the newest, and rewrite one field of it with
// a forged value and back as fast as it can.  MODE names the field: pub the message type, forged
// as a read request's; member member_id.proc_id of a read request, forged as a gateway's proc id;
// request request_id.value, forged as the previous request's.
static void RaceToggle(lib_ams::FShm &lane, algo::strptr mode) {
    pid_t parent = getppid();
    bool pub = mode == "pub";
    bool member = mode == "member";
    u64 off = lane.c_shmhdr->woff;
    ams::MsgHeader *last = NULL;
    u64 real = 0;
    u64 forged = 0;
    u64 nloop = 0;
    // getppid is a system call, so the loop asks it once per 4096 passes and spends the rest on the
    // slot.
    while ((++nloop & 4095) != 0 || getppid() == parent) {
        u64 woff = ((volatile ams::Shmhdr*)lane.c_shmhdr)->woff;
        while (off + sizeof(ams::MsgHeader) <= woff) {
            last = lib_ams::MsgAtOffset(lane, off);
            x2::ReadreqMsg *readreq = x2::ReadreqMsg_Castdown(*last);
            real = pub ? u64(last->type) : member && readreq ? u64(readreq->member_id.proc_id.value)
                : readreq ? readreq->request_id.value : 0;
            forged = pub ? u64(ams_MsgHeader_type_x2_ReadreqMsg) : member ? u64(lib_ams::MakeProcId(ams_Proctype_x2gw, 0, 0).value)
                : real - 1;
            last = pub || readreq ? last : NULL;
            off = lib_ams::AddOffset(off, last ? last->length : lib_ams::MsgAtOffset(lane, off)->length);
        }
        // Hold each value for a few stores, so a judge that reads the field twice sees both.
        x2::ReadreqMsg *readreq = (x2::ReadreqMsg*)last;
        for (int i = 0; last && i < 16; i++) {
            u64 value = i < 8 ? forged : real;
            if (pub) {
                ((volatile ams::MsgHeader*)last)->type = u32(value);
            } else if (member) {
                ((volatile x2::ReadreqMsg*)readreq)->member_id.proc_id.value = u32(value);
            } else {
                ((volatile x2::ReadreqMsg*)readreq)->request_id.value = value;
            }
        }
    }
}

// -test_race MODE:STREAM_ID: attack this native-api userproc's request lane toward the txn of
// STREAM_ID the way a hostile child would, so a test can check that the txn judges a private
// copy of each message:
//   pub      write PubMsgs with one record for STREAM_ID, which the lane must drop, while a
//            forked child that shares the ring flips the type of the newest message to a read
//            request's, so a filter that reads the type apart from the dispatch passes a PubMsg;
//   member   post read requests for STREAM_ID, a stream this principal never opened, while the
//            child flips member_id.proc_id in the newest slot to a gateway's proc id, so a judge
//            that reads the slot again admits a module's read;
//   request  post read requests for STREAM_ID, a stream this principal opened, while the child
//            flips request_id.value to the previous request's, so a txn that reads the slot
//            again inserts a cursor id that exists.
// No request ends, so a read that a lost race admitted keeps its cursor for the test to find.
// The toggler is a process, so this one stays single-threaded; it ends when killed here.
static void TestRace(algo::strptr spec) {
    algo::strptr mode = algo::Pathcomp(spec, ":LL");
    x2::StreamId stream_id;
    bool ok = x2::StreamId_ReadStrptrMaybe(stream_id, algo::Pathcomp(spec, ":LR"));
    bool pub = mode == "pub";
    bool member = mode == "member";
    vrfy(ok && (pub || member || mode == "request"), tempstr() << "x2read.bad_test_race" << Keyval("spec", spec)
         << Keyval("comment", "give -test_race MODE:STREAM_ID, MODE one of pub, member, request"));
    u64 nlane = u64(lib_x2cli::c_shm_req_N());
    lib_ams::FShm *lane = lib_x2cli::c_shm_req_Find(x2::PartPresentQ(stream_id) && nlane > 0 ? x2::part_Get(stream_id) % nlane : 0);
    vrfy(lane, tempstr() << "x2read.test_race_nolane" << Keyval("spec", spec)
         << Keyval("comment", "-test_race needs a direct read: run x2read as a native-api userproc"));
    pid_t toggler = fork();
    // With no toggler the posts race nothing, and a test that passed would prove nothing.
    vrfy(toggler != -1, tempstr() << "x2read.test_race_fork" << Keyval("errno", strerror(errno))
         << Keyval("comment", "raise the userproc's process limit"));
    if (toggler == 0) {
        RaceToggle(*lane, mode);
        _exit(0);
    }
    i32 npost = member || pub ? 20000 : 2000;
    x2::PubMetricMsg record;
    i32 nposted = 0;
    // A full lane takes no request, so the loop drains this process's lanes and asks again: the txn
    // reads the lane meanwhile, and the race needs every post to reach it.
    while (nposted < npost) {
        x2::RequestId request_id = x2read::NextRequestId();
        x2::MemberId member_id(lib_ams::_db.proc_id, stream_id, x2::MemberRole(x2_MemberRole_read));
        bool posted = true;
        if (pub) {
            (void)x2::PubMsg_FmtAlloc(lib_ams::GetAllocQueue(*lane), request_id, stream_id, algo::CurrUnTime()
                                      , x2::StreamId(), algo::SeqType(-1), x2::PubFlags(), x2::EpochEof(), 0, 0
                                      , algo::memptr((u8*)&record, sizeof(record)));
        } else {
            posted = lib_x2cli::ReadreqMsg_FmtShm(*lane, request_id, member_id, 0, u64(-1), 4096
                                                  , x2::FetchFlags(), x2::ReadreqOp(x2_ReadreqOp_begin), 0, 1) != NULL;
        }
        nposted += posted ? 1 : 0;
        // The toggler rewrites the newest message, so each waits until the txn has read it: the
        // message the txn judges is then always the one being rewritten.
        bool drained = false;
        do {
            lib_ams::zd_outshm_Step();
            lib_ams::cd_poll_read_Step();
            lib_ams::zd_wake_Step();// a signaled txn parks on an idle lane until its writer wakes it
            drained = drained || lib_ams::SlowestReaderOffset(*lane) >= lane->c_shmhdr->woff;
        } while (!drained);
    }
    kill(toggler, SIGKILL);
    waitpid(toggler, NULL, 0);
    prlog("x2read.test_race" << Keyval("mode", mode) << Keyval("npost", npost));
}

// Timer hook of th_testrace: run -test_race once, then issue the fetches it held back.
void x2read::TestRaceRun() {
    _db.test_race_done = true;
    TestRace(_db.cmdline.test_race);
    IssueHeldWork();
}

// Issue the work each fetch holds once the open that carried it finished.  A ranged fetch
// at opened sends its UGFetchMsg and advances to inprogress; a done window is not
// re-fetched.  A key read is the library's, which sends its queries itself.  Under -inorder
// a ranged fetch waits for the last open of a range, so the gateway's merge holds every
// stream's fetch before it serves a record.
void x2read::IssueHeldWork() {
    // Range fetches need the user-suspend bracket so the gateway starts the cross-stream merge
    // after every fetch of the batch is registered; a key query needs none.
    bool range = false;
    ind_beg(_db_zd_fetch_curs,fetch,_db) {
        range = range || (fetch.state == x2read_FetchState_opened && !fetch.keyread);
    }ind_end;
    bool direct = lib_x2cli::_db.cur_conn && lib_x2cli::DirreadQ(*lib_x2cli::_db.cur_conn);
    // a key read's openreq lasts until the read ends, and holds no range fetch back
    bool opening = false;
    ind_beg(_db_zd_openreq_curs, openreq, _db) {
        opening = opening || !openreq.keyspec.keyed;
    }ind_end;
    // -test_race runs once, ahead of the first direct read.  A lib_ams hook calls this function, and
    // the race drives lib_ams's read step itself, so the race runs from a timer and calls this
    // function again when it ends.
    if (direct && ch_N(_db.cmdline.test_race) && !_db.test_race_done) {
        hook_Set0(_db.th_testrace, TestRaceRun);
        ThScheduleIn(_db.th_testrace, algo::SchedTime());
        return;
    }
    // A stream whose open ends late would join the merge after it served past the stream,
    // so an in-order read sends its range fetches in one batch, after the last open.
    bool hold = _db.cmdline.inorder && opening;
    if (range && !direct && !hold) {
        FetchSuspend(true);
    }
    ind_beg(_db_zd_fetch_curs,fetch,_db) {
        if (fetch.keyread) {
            // the library's read sends its key queries
        } else if (hold) {
            // an in-order read sends its range fetches in one batch, once the last open ends
        } else if (fetch.state == x2read_FetchState_opened) {
            fetch.request_id = NextRequestId();
            x2::FetchFlags flags;
            x2::acklevel_Set(flags,(u8)_db.cmdline.acklevel);
            x2::hdronly_Set(flags,_db.cmdline.hdronly);
            // -test_badmsg writes a metric sample on the first request lane ahead of the read; a
            // native-api userproc's lane admits read requests only, so the txn drops and counts it.
            // It also defines, on the prmon ring, the status metric <owner>.proc.vmrss_bytes that
            // x2mon samples for this process, which x2mon drops and counts.
            lib_ams::FShm *badlane = direct && _db.cmdline.test_badmsg ? lib_x2cli::c_shm_req_Find(0) : NULL;
            if (badlane) {
                (void)lib_x2cli::PubMetricMsg_FmtShm(*badlane, x2::MetricId(), algo::CurrUnTime(), 0, 0);
            }
            if (badlane) {
                ForgeStatusDef(TestPrmonRing("-test_badmsg"));
            }
            lib_x2cli::Fetch(fetch.request_id, fetch.stream_id, u64(fetch.beg_seq), u64(fetch.end_seq), flags);
            // -test_placed sends the direct read's first begin to the txn it names with the placed bit
            // set, which a txn honors only as the gf txn of the stream (x2txn::PlacedHereQ)
            lib_x2cli::FDirread *selfplaced = direct && _db.cmdline.test_placed >= 0 ? lib_x2cli::ind_dirread_Find(fetch.request_id) : NULL;
            if (selfplaced) {
                lib_x2cli::DirreadRebind(*selfplaced, _db.cmdline.test_placed, true);
            }
            // -test_refetch sends the fetch's frame verbatim (same request id) that many more times,
            // past the library: duplicate asks a correct server collapses onto one live fetch
            lib_x2cli::FConn *conn = _db.cmdline.test_refetch ? lib_x2cli::StreamConn(fetch.stream_id) : NULL;
            for (u32 i = 0; conn && i < _db.cmdline.test_refetch; i++) {
                lib_x2cli::SendFetch(*conn, fetch.request_id, fetch.stream_id, u64(fetch.beg_seq), u64(fetch.end_seq), flags);
            }
            fetch.state = x2read::FetchState(x2read_FetchState_inprogress);
        }
    }ind_end;
    if (range && !direct && !hold) {
        FetchSuspend(false);
    }
}

// Mark as ended the request this end-of-request names, and exit the main loop once no
// fetch is outstanding.  An empty bounded window (@0..eof on an empty stream) delivers
// no record, so the end-of-request is the only completion signal; it follows the fetch's
// records on one ordered channel, so ending the fetch there loses none.  The end of a
// range read's open sends its fetches; the end of a flush opens the history read waiting
// for it; the one end of a key read (lib_x2cli::ReadOpenList) ends each fetch of it.
void x2read::In_GUEndRequestMsg(x2::GUEndRequestMsg &msg) {
    x2read::FOpenreq *openreq = ind_openreq_Find(msg.request_id);
    x2read::FFetch *fetch_ended = NULL;
    if (openreq == NULL) {
        ind_beg(_db_zd_fetch_curs,fetch,_db) if (fetch.state == x2read_FetchState_inprogress && !fetch.keyread && fetch.request_id == msg.request_id) {
            fetch_ended = &fetch;
        }ind_end;
    }
    if (openreq != NULL && openreq->p_read) {
        // a read the library failed itself says why in its end; a refusal of the gateway's
        // printed as its error already, and its end carries no text
        if (msg.retcode != 0 && ch_N(text_Getary(msg)) > 0) {
            prlog("x2read.error" << Keyval("addr", openreq->spec) << Keyval("comment", text_Getary(msg)));
            algo_lib::_db.exit_code = 1;
        }
        ind_beg(_db_zd_fetch_curs, fetch, _db) if (fetch.keyread && fetch.request_id == msg.request_id) {
            verblog("key read on "<<fetch.name<<":"<<fetch.stream_id<<" ended" << Keyval("retcode", msg.retcode));
            fetch.state = x2read::FetchState(x2read_FetchState_done);
        }ind_end;
        openreq_Delete(*openreq);
        if (AllDoneQ()) {
            algo_lib::ReqExitMainLoop();
        }
    } else if (openreq != NULL && openreq->keyspec.keyed) {
        OpenKeyRead(*openreq, algo::aryptr<algo::cstring>(&openreq->spec, 1));
    } else if (openreq != NULL) {
        openreq_Delete(*openreq);
        IssueHeldWork();
    } else if (fetch_ended != NULL) {
        verblog("fetch on "<<fetch_ended->name<<":"<<fetch_ended->stream_id<<" ended by the gateway");
        fetch_ended->state = x2read::FetchState(x2read_FetchState_done);
        if (AllDoneQ()) {
            algo_lib::ReqExitMainLoop();
        }
    }
}

// Write BYTES to stdout as they are.  Under -format:bin x2dump reads each message by its
// length, so a separator would corrupt the next header.
void x2read::WriteBin(algo::strptr bytes) {
    errno_vrfy_(algo::WriteFile(algo::Fildes(1), (u8*)bytes.elems, bytes.n_elems));
}

// Print OUT, the printed text of one message, unless -inc names a regx that OUT
// does not match.  The regx matches the complete printed text -- the header
// shown by -hdr plus the payload, across all its lines, or the row line of a key
// read -- so it can select by anything the user would see.  Under -format:bin
// OUT is the message's bytes, which the regx matches and which go out whole.
static void PrintOut(algo::strptr out) {
    if (ch_N(x2read::_db.cmdline.inc) > 0 && !Regx_Match(x2read::_db.regx_inc, out)) {
        // filtered out
    } else if (x2read::_db.cmdline.format == command_x2read_format_bin) {
        x2read::WriteBin(out);
    } else {
        prlog(out);
    }
}

// Print MSG in the format the command line names, through the -inc filter of
// PrintOut.
void x2read::PrintMsgFmt(ams::MsgHeader &msg){
    tempstr out;
    FormatMsgFmt(msg, out);
    PrintOut(out);
}

// Append MSG to OUT in the format the command line names.
void x2read::FormatMsgFmt(ams::MsgHeader &msg, algo::cstring &out){
    algo::MsgFmt fmt;
    // Every format decodes the message except -format:ssim, which prints the x2 message as a
    // compact ssim tuple with the payload raw.
    fmt.pretty=x2read::_db.cmdline.format != command_x2read_format_ssim;
    // -hdr shows the committed message header above the payload; without it only the payload
    fmt.strip = x2read::_db.cmdline.hdr ? 0 : INT_MAX;
    fmt.showlen=true;
    if (x2read::_db.cmdline.format == command_x2read_format_bin){
        fmt.format = algo_MsgFmt_format_bin;
    } else if (x2read::_db.cmdline.format == command_x2read_format_cut) {
        h_convert_Set1(fmt,fmt,x2read::Print_Cut);
    }
    lib_ams::PrintMsg(fmt, msg, out);
}


// -field: print the field the path names of each message record MSG carries, one line per
// message, or the reason it is absent.
void x2read::PrintField(x2::Txnmsg &msg) {
    ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
        prlog(lib_x2cli::FieldGet(payload, _db.cmdline.field));
    }ind_end;
}

// True when every window and key read has been answered, the reader's exit condition: no
// open or key read is out, and every fetch is done.  A finished fetch stays in state done,
// because its consumed position stops a reconnect's re-open from reading the window twice.
bool x2read::AllDoneQ() {
    bool ret = ind_openreq_N() == 0;
    ind_beg(x2read::_db_zd_fetch_curs, fetch, x2read::_db) {
        ret = ret && fetch.state == x2read_FetchState_done;
    }ind_end;
    return ret;
}

// The name a watch report prints STREAM_ID under: the path the gateway's echo gave it, or
// the id before the echo.
tempstr x2read::WatchStreamName(x2::StreamId stream_id) {
    x2read::FWatchstream *watchstream = ind_watchstream_Find(stream_id);
    tempstr ret;
    if (watchstream) {
        ret << watchstream->path;
    } else {
        ret << stream_id;
    }
    return ret;
}

// The gateway's echo of a stream the -watch covers (or, with gone set, one a prefix no
// longer covers).  Keep the id and path pair so reports print under the path, and print
// the echo as a line, since a directory watch's echoes list what it covers.
void x2read::In_GUWatchMsg(x2::GUWatchMsg &msg) {
    x2read::FWatchstream *watchstream = ind_watchstream_Find(msg.stream_id);
    if (msg.gone) {
        if (watchstream) {
            watchstream_Delete(*watchstream);
        }
    } else {
        if (!watchstream) {
            watchstream = &watchstream_Alloc();
            watchstream->stream_id = msg.stream_id;
            vrfy_(watchstream_XrefMaybe(*watchstream));
        }
        watchstream->path = path_Getary(msg);
    }
    report::x2read_watch out;
    out.stream = path_Getary(msg);
    out.stream_id = msg.stream_id;
    out.gone = msg.gone;
    prlog(out);
}

// An eof report on a -watch:eof watch: print the four positions the gateway answered with,
// naming the stream by its echoed path or its id.  Each report prints as it arrives, since a
// watch has no end; the gap between eof and eof_level is the commit lag.
void x2read::In_GUEofMsg(x2::GUEofMsg &msg) {
    report::x2read_eof out;
    out.stream = WatchStreamName(msg.stream_id);
    out.acklevel = msg.acklevel;
    out.eof = msg.eof;
    out.eof_level = msg.eof_level;
    out.part_eof = msg.part_eof;
    out.part_eof_level = msg.part_eof_level;
    out.size_bytes = msg.size_bytes;
    prlog(out);
}

// A prefix's snapshot is complete: what the gateway sends on it from here on is
// change rather than the table as it stood.
//
// A read watching for changes ignores this, since it has nothing to do with the
// rows.  A read bounded at eof is the reason the report exists: it asked for the
// table as it stands, and no row can tell it that the last one has arrived -- a
// snapshot row carries seq 0 and a change carries the record's seq, so the two
// are told apart one at a time, and a prefix holding no rows sends nothing at
// all.  The read ends once every prefix it named is bounded and has reported.
void x2read::In_GUWatchEndMsg(x2::GUWatchEndMsg &msg) {
    algo::strptr path = path_Getary(msg);
    ind_beg(x2read::_db_watchend_curs, watchend, x2read::_db) {
        if (strptr(watchend.path) == path) {
            watchend.ended = true;
        }
    }ind_end;
    if (WatchDoneQ()) {
        algo_lib::ReqExitMainLoop();
    }
}

// A member report on a -watch:member watch: print the member's row as reported, naming the
// stream by its echoed path or its id.  The first burst is the table, and each later line is
// one member's heartbeat, or its row going when `gone` is set.
void x2read::In_GUMemberMsg(x2::GUMemberMsg &msg) {
    report::x2read_member out;
    out.stream = WatchStreamName(msg.hb.member_id.stream_id);
    out.proc = msg.hb.member_id.proc_id;
    out.role = msg.hb.member_id.role;
    out.flags = msg.hb.flags;
    out.epoch = msg.hb.epoch;
    out.beg = msg.hb.beg;
    out.next_seq = msg.hb.next_seq;
    out.settle = msg.hb.settle;
    out.size_bytes = msg.hb.size_bytes;
    out.load = msg.hb.load;
    out.elected = msg.elected;
    out.gone = msg.gone;
    prlog(out);
}

// A key query (name[key]) miss arrives as a del-flagged KeyedMsg with no payload in the
// answer's x2.GUQueryRecMsg, naming the missed key, which is reported.  The gateway's end of
// the request answers the key (In_GUEndRequestMsg).
void x2read::In_KeyedMsg(x2::KeyedMsg &msg) {
    prlog("x2read.error "
          <<Keyval("key",key_Getary(msg))
          <<Keyval("comment","Record not found")
          );
}

// Return the mean of BAR, vmin + vsum / nsec rounded to the nearest unit, or
// vmin for a bar that covers no second.  The quotient is taken in u64 and the
// sum held at the largest i64, so a bar of the full range prints its top.
static i64 BarMean(x2::MetricBar &bar) {
    u64 off = 0;
    if (bar.nsec > 0) {
        off = bar.vsum / bar.nsec + (bar.vsum % bar.nsec >= bar.nsec - bar.vsum % bar.nsec ? 1 : 0);
    }
    u64 room = u64(INT64_MAX) - u64(bar.vmin);
    return off > room ? INT64_MAX : i64(u64(bar.vmin) + off);
}

// Print each bar of metric block MSG as an x2read.Bar row, each value a
// decimal of the digits the block says, or an error when its data does not
// decode.
static void PrintBars(x2::MetricBlockMsg &msg) {
    int digits = 0;
    i64 period = msg.period.value / 1000000000;
    algo::ByteAry buf;
    algo::aryptr<x2::MetricBar> bar((x2::MetricBar*)ary_AllocN(buf, msg.nbar * ssizeof(x2::MetricBar)).elems, msg.nbar);
    if (!lib_x2prot::DecodeMetricBar(x2::data_Getary(msg), bar, digits)) {
        prerr("x2read.bad_block" << Keyval("metric", x2::metric_Getary(msg)) << Keyval("nbar", msg.nbar));
    } else {
        for (int i = 0; i < msg.nbar; i++) {
            x2::MetricBar &elem = bar[i];
            x2read::Bar row;
            row.metric = x2::metric_Getary(msg);
            algo::TimeStruct_Print(algo::GetGMTimeStruct(algo::UnTime((msg.tfirst.value / 1000000000 + i * period) * 1000000000)), row.start, "%Y-%m-%dT%TZ");
            row.period = period;
            lib_x2prot::MetricValue_Print(elem.vmin, digits, row.vmin);
            lib_x2prot::MetricValue_Print(elem.vmax, digits, row.vmax);
            lib_x2prot::MetricValue_Print(elem.vend, digits, row.vend);
            lib_x2prot::MetricValue_Print(BarMean(elem), digits, row.mean);
            row.nsec = elem.nsec;
            row.n = elem.n;
            prlog(row);
        }
    }
}

// One block of a metric's bars, a record of an answer to a read of a metric at
// a resolution, <path>:<name>[<metric>]@<range>: printed as it came, in the
// read's format, or bar by bar with -bars.
void x2read::In_MetricBlockMsg(x2::MetricBlockMsg &msg) {
    if (_db.cmdline.bars) {
        PrintBars(msg);
    } else if (_db.cmdline.format != command_x2read_format_none) {
        PrintMsgFmt(Castbase(msg));
    }
}

// One answer MSG of a key read: each record it carries is read as a fetched record or a
// key miss.  An x2.Key closing a full page is the library's, which asks for the next page.
void x2read::In_GUQueryRecMsg(x2::GUQueryRecMsg &msg) {
    ind_beg(x2::GUQueryRecMsg_rec_curs, rec, msg) {
        if (!x2::Key_Castdown(rec)) {
            x2read::In_Dispatch(rec);
        }
    }ind_end;
}

// A gap MSG: positions [beg,end) of a stream this read asked for are gone, freed by
// retention on every holder.  Print the gap where a record would be and read on at END; a
// gap that finishes the range ends the read.
void x2read::In_GapMsg(x2::GapMsg &msg) {
    x2read::FFetch *fetch = ind_fetch_Find(msg.stream_id);
    if (fetch && fetch->state == x2read_FetchState_inprogress && !fetch->keyread) {
        if (_db.cmdline.format != command_x2read_format_none && _db.cmdline.format != command_x2read_format_trafmsg) {
            PrintMsgFmt(Castbase(msg));
        }
        i64_UpdateMax(fetch->beg_seq, i64(msg.end.value));
        if (fetch->beg_seq >= fetch->end_seq) {
            verblog("fetch on "<<fetch->name<<":"<<fetch->stream_id<<" satisfied by a gap");
            fetch->state = x2read::FetchState(x2read_FetchState_done);
            if (AllDoneQ()) {
                algo_lib::ReqExitMainLoop();
            }
        }
    }
}

// Post FETCH again at its head under the same request id, as a reader restarting from where
// it stands does after a gap (-test_repost).  The fetch is marked, so it reposts once.
static void FetchRepost(x2read::FFetch &fetch) {
    lib_x2cli::FConn *conn = lib_x2cli::StreamConn(fetch.stream_id);
    if (conn) {
        x2::FetchFlags flags;
        x2::acklevel_Set(flags, (u8)x2read::_db.cmdline.acklevel);
        x2::hdronly_Set(flags, x2read::_db.cmdline.hdronly);
        lib_x2cli::SendFetch(*conn, fetch.request_id, fetch.stream_id, u64(fetch.beg_seq), u64(fetch.end_seq), flags);
    }
    prlog("x2read.repost" << Keyval("stream", fetch.name) << Keyval("request_id", fetch.request_id)
          << Keyval("head", fetch.beg_seq) << Keyval("conn", conn != NULL));
    fetch.reposted = true;
}

// Return the ssim row that RECORD carries first: the x2.SsimMsg that its first
// message is, inside a response envelope or not, or NULL for any other record.
static x2::SsimMsg *RowOfRecord(x2::Txnmsg &record) {
    ams::MsgHeader *msg = lib_x2prot::TxnmsgFirst(record);
    return msg ? x2::SsimMsg_Castdown(lib_x2prot::UnwrapResponse(*msg)) : NULL;
}

// Return the path the read opened STREAM_ID by, which names the sender of a record when a key
// read of a directory reads its streams one by one; empty for a stream the read reaches through
// its partition (-parent), which no fetch of its own opened.
static algo::strptr StreamPath(x2::StreamId stream_id) {
    x2read::FFetch *own = x2read::ind_fetch_Find(stream_id);
    return own ? algo::strptr(own->name) : algo::strptr();
}

// Print a report.x2read_ssim line for each ssim row that RECORD carries, each at
// the position its message has on the stream FETCH reads.
//
// A record carries one or more messages, and each message takes a position of
// its own: a record at position 31 that carries two messages holds 31 and 32.
// Say a writer sends a request and its cancel in one burst.  The gateway packs
// both produces into one record, and a reader that printed the first row alone
// would never learn of the cancel.  A reader that printed both at 31 would resume
// at 32 and read the cancel a second time.  So every row prints on a line of its
// own, at its own message's position.
static void PrintRows(x2read::FFetch &fetch, x2::Txnmsg &record) {
    report::x2read_ssim out;
    out.seq = lib_x2prot::StreamSeq(record, fetch.stream_id).value;
    out.stream_id = x2::StreamOf(record.stream_id);
    out.path = StreamPath(out.stream_id);
    ind_beg(x2::Txnmsg_payload_curs, payload, record) {
        x2::SsimMsg *row = x2::SsimMsg_Castdown(lib_x2prot::UnwrapResponse(payload));
        if (row) {
            out.verb = row->verb;
            out.data = data_Getary(*row);
            PrintOut(tempstr() << out);
        }
        out.seq++;
    }ind_end;
}

// Print RECORD, which carries no ssim row, as one report.x2read_record line at its
// position on the stream FETCH reads, with the text PrintMsgFmt would print as
// one quoted attribute.
//
// A reader of rows reads x2read's output one line per row.  The writer of a
// record chooses its bytes, and a raw print of a record whose text holds a
// newline and a report.x2read_ssim tuple would add a row that no record
// carries, naming any stream.  Quoted, the text stays on its own line, and a
// reader of report.x2read_ssim refuses that line.
static void PrintRecord(x2read::FFetch &fetch, x2::Txnmsg &record) {
    report::x2read_record out;
    out.seq = lib_x2prot::StreamSeq(record, fetch.stream_id).value;
    out.stream_id = x2::StreamOf(record.stream_id);
    out.path = StreamPath(out.stream_id);
    tempstr text;
    x2read::FormatMsgFmt(Castbase(record), text);
    out.data = algo::TrimmedRight(text);
    PrintOut(tempstr() << out);
}

// Print each message of RECORD, which FETCH reads, as one line of the OTLP JSON export it holds
// (lib_otlp::GetRequest, lib_otlp::ReqToJson): a record of x2gw's OTLP route, keyed by its trace
// id or not, or a record a Collector's kafka exporter wrote to a topic /topic/<name> or one of
// its part-N streams, whose name gives the signal (lib_otlp::TopicSignal); a stream read by
// another name has no topic.  A time marker holds no batch and prints nothing.  A message of
// another kind prints x2read.not_otlp with its stream and position to standard error, so
// standard output holds only OTLP JSON, and the run goes on and exits 1.
static void PrintOtlp(x2read::FFetch &fetch, x2::Txnmsg &record) {
    lib_otlp::Otlpreq req;
    tempstr topic(lib_x2prot::TopicName(fetch.name));
    if (ch_N(topic) == 0) {
        topic = lib_x2prot::TopicName(algo::Pathcomp(fetch.name, "/RL"));
    }
    req.topic = lib_otlp::TopicSignal(topic);
    u64 seq = lib_x2prot::StreamSeq(record, fetch.stream_id).value;
    ind_beg(x2::Txnmsg_payload_curs, payload, record) {
        tempstr text;
        bool ok = lib_otlp::GetRequest(payload, req) && lib_otlp::ReqToJson(req, text);
        if (ok) {
            PrintOut(text);
        } else if (!req.marker) {
            prerr("x2read.not_otlp" << Keyval("path", StreamPath(x2::StreamOf(record.stream_id))) << Keyval("seq", seq)
                  << Keyval("comment", "the message is no OTLP record of the route or of an OTLP topic"));
            algo_lib::_db.exit_code = 1;
        }
        seq++;
    }ind_end;
}

// Print data from Fetch Response
// each record could contain Record, KeyedMsg, or another X2 message.
//
// A record that a key read of anything but plain keys answers with a row of an ssim table, as
// every key of /sys/cmd is, prints the way a row of the cluster's tables prints:
// a report.x2read_ssim line with the record's position, its stream, its verb and
// the row, one line for each row the record carries (PrintRows).  A read of a partition prints the rows its keyed streams carry the
// same way, so a reader of several keyed streams in the order of their partition
// tells them apart by the stream.  The position is the record's on the stream
// the read names.  A reader of the tables parses one line per row, the same for
// a snapshot and for each change after it.  A record of such a read that carries
// no row prints as one quoted report.x2read_record line (PrintRecord), so every
// line of a row read is one tuple.  A -parent read names streams and reads them
// through their partitions, so such a record prints as a read of its stream does.
// -hdr and a format other than human print the record whole.
void x2read::In_Txnmsg(x2::Txnmsg &msg) {
    // The record carries a position on each of its streams; the fetch we opened names one of
    // them.
    x2read::FFetch *fetch = ind_fetch_Find(x2::StreamOf(msg.stream_id));
    if (!fetch) {
        fetch = ind_fetch_Find(x2::PartOf(msg.stream_id));
    }
    if (!fetch) {
        fetch = ind_fetch_Find(x2::LaneOf(msg.stream_id));
    }
    if (fetch && fetch->state == x2read_FetchState_inprogress) {
        bool rowread = fetch->keyspec.keyed || x2::PartQ(fetch->stream_id);
        bool asrow = rowread && _db.cmdline.format == command_x2read_format_human && !_db.cmdline.hdr && ch_N(_db.cmdline.field) == 0;
        bool row = asrow && RowOfRecord(msg) != NULL;
        if (_db.cmdline.format == command_x2read_format_none) {
            // don't do anything
        } else if (_db.cmdline.format == command_x2read_format_otlp) {
            PrintOtlp(*fetch, msg);
        } else if (row) {
            PrintRows(*fetch, msg);
        } else if (ch_N(_db.cmdline.field) > 0) {
            PrintField(msg);
        } else if (_db.cmdline.bars) {
            ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
                if (x2::MetricBlockMsg *block = x2::MetricBlockMsg_Castdown(payload)) {
                    PrintBars(*block);
                }
            }ind_end;
        } else if (_db.cmdline.format == command_x2read_format_trafmsg){
            ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
                if (x2::TrafMsg *trafmsg = x2::TrafMsg_Castdown(payload)) {
                    x2::TrafMsg trafmsg_out;
                    trafmsg_out.stream_id = x2::StreamOf(msg.stream_id);
                    trafmsg_out.src = trafmsg->src;
                    trafmsg_out.seq_x2traf = trafmsg->seq_x2traf;
                    trafmsg_out.bytes_total = trafmsg->bytes_total;
                    trafmsg_out.timestamps = trafmsg->timestamps;
                    if (trafmsg_out.timestamps.x2traf.value != 0) {
                        trafmsg_out.timestamps.x2txn = msg.seq_time;
                        trafmsg_out.timestamps.x2read = algo::CurrUnTime();
                    }
                    WriteBin(algo::strptr((char*)&trafmsg_out, trafmsg_out.length));
                }
            }ind_end;
        } else if (asrow && !_db.cmdline.parent) {
            PrintRecord(*fetch, msg);
        } else {
            PrintMsgFmt(Castbase(msg));
        }

        // The key read's one end ends a key read's fetch (In_GUEndRequestMsg); a ranged fetch
        // retires once its consumed position reaches end_seq.
        bool satisfied = false;
        if (fetch->keyread) {
            // the end of the request decides
        } else {
            // the record covers TxnmsgSpan positions from its own, and the gateway sliced it to this
            // fetch's range, so consuming it moves the head past every position it carries
            if (lib_x2prot::TxnmsgCoversQ(msg, fetch->stream_id, algo::SeqType(u64(fetch->beg_seq)))) {
                fetch->beg_seq = i64(lib_x2prot::RunEnd(msg, fetch->stream_id).value);
            }
            satisfied = fetch->beg_seq >= fetch->end_seq;
        }
        if (satisfied) {
            verblog("fetch on "<<fetch->name<<":"<<fetch->stream_id<<" satisfied");
            fetch->state = x2read::FetchState(x2read_FetchState_done);
            if (AllDoneQ()) {
                algo_lib::ReqExitMainLoop();
            }
        }
        // a record carries one or more messages, and the report counts messages
        _db.report.tot_msgs += lib_x2prot::TxnmsgSpan(msg);
        _db.report.tot_bytes += msg.length;
        if (_db.cmdline.test_repost > 0 && !fetch->reposted && !satisfied && _db.report.tot_msgs >= _db.cmdline.test_repost) {
            FetchRepost(*fetch);
        }
    }
}

// Refuse an argument list that names one stream with two different addresses
// unless both name plain keys.  The read keeps one fetch per stream.  Plain keys
// on one stream ride one key query together, and the same address given twice
// collapses onto the one fetch, but any other address sets the fetch's range, so
// a second address on the stream would replace the first one's range or go
// unread.
//
// With -parent, refuse an argument list whose streams carry different ranges.  A
// parent read fetches each partition once, for every stream of it the list
// names, so `/a@0..3 /b@100..eof` on one partition would read one range for both
// and print records of each outside its own.
static void CheckStreamArgs() {
    ind_beg(command::x2read_stream_curs, raw_a, x2read::_db.cmdline) {
        algo::tempstr name_a, range_a;
        x2::Keyspec keyspec_a;
        bool ok_a = lib_x2prot::SplitKeyAddr(raw_a, name_a, range_a, keyspec_a);
        ind_beg(command::x2read_stream_curs, raw_b, x2read::_db.cmdline) {
            algo::tempstr name_b, range_b;
            x2::Keyspec keyspec_b;
            bool other = ok_a && raw_a != raw_b && lib_x2prot::SplitKeyAddr(raw_b, name_b, range_b, keyspec_b);
            bool same = other && name_a == name_b;
            vrfy(!same || (lib_x2cli::KeyPlainQ(keyspec_a) && lib_x2cli::KeyPlainQ(keyspec_b)), tempstr() << "x2read.same_stream" << Keyval("arg", raw_a) << Keyval("other", raw_b)
                 << Keyval("comment", "a stream named with two addresses takes plain keys alone, name[key]; read a prefix, a key range or a position range with an x2read of its own"));
            vrfy(!(other && x2read::_db.cmdline.parent && range_a != range_b), tempstr() << "x2read.parent_range" << Keyval("arg", raw_a) << Keyval("other", raw_b)
                 << Keyval("comment", "a parent read fetches each partition once for all its streams, so every stream takes the same range"));
        }ind_end;
    }ind_end;
}

// Iterate cmdline.stream Tary; for each entry parse name, name@range, or a key
// address (name[key], name[a]..[b], name:index[...]), allocate an FOpenreq, and send
// the open.  An argument list that names a stream with two different addresses is
// refused first, unless both name plain keys (CheckStreamArgs).  A key address the
// library refuses (lib_x2cli::KeyAddrRefusal) is refused here, before any read, and so
// is a key address under -parent, since a key read reads its stream by key.  The plain
// keys of one stream name ride one key read, in the order of the arguments, opened at
// the first of them; any other key address is a key read of its own, and with -flush a
// history read waits for its flush (SendFlush).  Cost: O(args x streams with plain keys).
void x2read::SendOpenStream() {
    CheckStreamArgs();
    algo::StringAry plainname;
    ind_beg(command::x2read_stream_curs, raw, _db.cmdline) {
        algo::tempstr name, rangestr;
        x2::Keyspec keyspec;
        vrfy(lib_x2prot::SplitKeyAddr(raw, name, rangestr, keyspec), tempstr() << "x2read.bad_addr" << Keyval("arg", raw)
             << Keyval("comment", "a key address is name[key], name[prefix%], name[key]@range, name[a]..[b], name:index[...] or name:index[id]@range, a key encoded with %XX"));
        tempstr refusal(lib_x2cli::KeyAddrRefusal(keyspec, rangestr));
        vrfy(ch_N(refusal) == 0, tempstr() << "x2read.bad_range" << Keyval("arg", raw) << Keyval("comment", refusal));
        vrfy(!(keyspec.keyed && _db.cmdline.parent), tempstr() << "x2read.parent_key" << Keyval("arg", raw)
             << Keyval("comment", "a key address reads its stream by key; -parent takes streams and position ranges"));
        bool plain = lib_x2cli::KeyPlainQ(keyspec);
        bool grouped = false;
        for (int i = 0; plain && i < ary_N(plainname); i++) {
            grouped = grouped || ary_qFind(plainname, i) == name;
        }
        if (!grouped) {
            x2read::FOpenreq &openreq = openreq_Alloc();
            openreq.request_id = NextRequestId();
            openreq.keyspec = keyspec;
            vrfy(x2read::openreq_XrefMaybe(openreq), algo_lib::_db.errtext);
            // the address the read reports under; plain keys of a stream under their first
            openreq.spec = raw;
            if (plain) {
                ary_Alloc(plainname) = name;
                algo::StringAry specs;
                ind_beg(command::x2read_stream_curs, other, _db.cmdline) {
                    algo::tempstr name_b, range_b;
                    x2::Keyspec keyspec_b;
                    if (lib_x2prot::SplitKeyAddr(other, name_b, range_b, keyspec_b) && name_b == name && lib_x2cli::KeyPlainQ(keyspec_b)) {
                        ary_Alloc(specs) = other;
                    }
                }ind_end;
                OpenKeyRead(openreq, ary_Getary(specs));
            } else if (keyspec.keyed && keyspec.hist && _db.cmdline.flush) {
                SendFlush(openreq);
            } else if (keyspec.keyed) {
                OpenKeyRead(openreq, algo::aryptr<algo::cstring>(&raw, 1));
            } else {
                if (ch_N(rangestr) > 0) {
                    vrfy(lib_x2prot::Msgrange_ParseStr(rangestr, openreq.range),
                         tempstr() << "x2read.bad_range " << rangestr);
                } else {
                    // No range: start where the open says (the stream's beginning, or a reference's
                    // checkpoint) and follow forever.
                    openreq.range.beg.symbol = x2_Seqexpr_symbol_open;
                    openreq.range.follow = true;
                    openreq.range.end.symbol = x2_Seqexpr_symbol_inf;
                }
                SendOpenreq(openreq, name);
            }
        }
    }ind_end;
}

// How often this read re-asks its boost, and the most ids one ask may name.  The gateway
// drops a boost six seconds after the last ask, so a two-second renewal survives two lost
// asks; the batch is the gateway's limit on one UGBoostMetricMsg.
enum { BOOST_RENEW_SEC = 2, BOOST_ID_BATCH = 100 };

// Ask the gateway on CONN to sample IDS this read's -boost times faster, in batches the
// gateway accepts.  The ask starts and renews a boost.  CONN must hold the metric
// subscription of the ids' node, since the gateway admits a boost only on such a session.
static void SendBoost(lib_x2cli::FConn &conn, algo::aryptr<x2::MetricId> ids) {
    for (int i = 0; i < ids.n_elems; i += BOOST_ID_BATCH) {
        int n = i32_Min(BOOST_ID_BATCH, ids.n_elems - i);
        x2::UGBoostMetricMsg *out = x2read::UGBoostMetricMsg_FmtByteAry(x2read::_db.msgbuf, x2read::NextRequestId(), x2read::_db.cmdline.boost, algo::aryptr<x2::MetricId>(ids.elems + i, n));
        verblog("out "<<*out);
        out_WriteReserve(conn, x2read::_db.msgbuf.ary_elems, x2read::_db.msgbuf.ary_n);
        lib_x2cli::ConnRoomSync(conn);
    }
}

// Renew the boost on every boostable metric this read has seen defined, every
// BOOST_RENEW_SEC once the first is known.  Each run of ids whose nodes share a holder's
// connection goes out as one ask; an id whose node has no holder logged in waits for a later
// firing, and the renewals re-establish the boost on the new session.
void x2read::BoostRenew() {
    algo::aryptr<x2::MetricId> ids = boost_id_Getary();
    int beg = 0;
    for (int i = 1; i <= ids.n_elems; i++) {
        lib_x2cli::FConn *conn = lib_x2cli::MsubConn(ids.elems[beg].proc_id);
        bool run_end = i == ids.n_elems || lib_x2cli::MsubConn(ids.elems[i].proc_id) != conn;
        if (run_end && conn) {
            SendBoost(*conn, algo::aryptr<x2::MetricId>(ids.elems + beg, i - beg));
        }
        if (run_end) {
            beg = i;
        }
    }
}

// A metric's definition on the metric subscription: print it, so a reader sees each metric
// named once before its updates.  Under -format:bin write it whole, since it alone maps a
// metric id to its name.  With -boost, ask for a boostable metric at once on the connection
// the definition arrived on, because the definition's id is the only handle a boost can
// name; keep the id for BoostRenew, whose first id arms the timer.
void x2read::In_GUDefMetricMsg(x2::GUDefMetricMsg &msg) {
    if (_db.cmdline.format == command_x2read_format_bin) {
        WriteBin(algo::strptr((char*)&msg, msg.length));
    } else {
        prlog(msg);
    }
    if (_db.cmdline.boost > 0 && msg.metric_boost) {
        bool known = false;
        ind_beg(x2read::_db_boost_id_curs, id, _db) {
            known = known || id == msg.metric_id;
        }ind_end;
        if (!known) {
            boost_id_Alloc() = msg.metric_id;
        }
        if (boost_id_N() == 1) {
            hook_Set0(_db.th_boost, BoostRenew);
            ThScheduleRecur(_db.th_boost, algo::ToSchedTime(BOOST_RENEW_SEC));
        }
        x2::MetricId ids[1] = { msg.metric_id };
        SendBoost(*lib_x2cli::_db.cur_conn, algo::aryptr<x2::MetricId>(ids, 1));
    }
}

// A metric's retirement on the metric subscription: print it, and drop the id from the
// boost list, since a later definition may reuse the id.  Under -format:bin write it whole.
void x2read::In_GUUndefMetricMsg(x2::GUUndefMetricMsg &msg) {
    if (_db.cmdline.format == command_x2read_format_bin) {
        WriteBin(algo::strptr((char*)&msg, msg.length));
    } else {
        prlog(msg);
    }
    i64 at = -1;
    for (i64 i = 0; i < boost_id_N() && at < 0; i++) {
        if (boost_id_qFind(i) == msg.metric_id) {
            at = i;
        }
    }
    if (at >= 0) {
        boost_id_Remove(at);
    }
}

// A batch of folded metric updates on the metric subscription: print one update per line.
// Under -format:bin write the batch whole as one message.
void x2read::In_GUUpdateMetricMsg(x2::GUUpdateMetricMsg &msg) {
    if (_db.cmdline.format == command_x2read_format_bin) {
        WriteBin(algo::strptr((char*)&msg, msg.length));
    } else {
        ind_beg(x2::GUUpdateMetricMsg_update_curs, update, msg) {
            prlog(update);
        }ind_end;
    }
}

// Tell the gateway how this reader wants its streams delivered: under -inorder as one
// merged order, otherwise as records arrive.  Sent once per connection, so the reader's
// mode overrides the gateway's default.
void x2read::SendInorder() {
    x2::UGSetInorderMsg &msg = *UGSetInorderMsg_FmtByteAry(_db.msgbuf,_db.cmdline.inorder);
    verblog("out "<<msg);
    out_WriteReserve(*lib_x2cli::_db.cur_conn,_db.msgbuf.ary_elems,_db.msgbuf.ary_n);
    lib_x2cli::ConnRoomSync(*lib_x2cli::_db.cur_conn);
}

// Stop reading and exit gracefully, on SIGUSR1 and SIGTERM.  A caller bounding a read with
// `timeout` reads the message count from the report printed on the way out, which ending
// the main loop prints.  lib_ams::Init installs this stop but a pure TCP client never
// reaches it, so x2read installs it itself, as lib_ams::Terminate's default does.
void x2read::Sig(int) {
    algo_lib::ReqExitMainLoop();
}


void x2read::ProgressReport() {
    _db.report.time = algo::CurrUnTime();
    double dt          = double_Max(1e-10,algo::ToSecs(_db.report.time - _db.last_report.time));

    _db.report.msg_sec   = (_db.report.tot_msgs - _db.last_report.tot_msgs)/dt;
    _db.report.mb_sec = (_db.report.tot_bytes - _db.last_report.tot_bytes)/dt/1e6;
    _db.report.elapsed   = algo::ToSecs(_db.report.time - _db.start_time);
    _db.report.n_connect    = lib_x2cli::_db.n_connect;
    _db.report.n_disconnect = lib_x2cli::_db.n_disconnect;

    prlog(_db.report);
    _db.last_report      = _db.report;
}

// Return the SQL regx that a metric watch subscribes with: the patterns the
// positional args name, any of which a metric's name may match.  One arg is
// its own pattern, and several are joined as alternatives.
algo::tempstr x2read::GetMetricRegx() {
    algo::tempstr ret;
    bool several = command::stream_N(_db.cmdline) > 1;
    algo::ListSep ls("|");
    ind_beg(command::x2read_stream_curs, pattern, _db.cmdline) {
        if (several) {
            ret << ls << "(" << pattern << ")";
        } else {
            ret << pattern;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

void x2read::Main() {
    // a record's bytes are its writer's: a terminal shows them escaped, and a raw format
    // (-format:bin, -format:trafmsg; WriteBin), which no escape may change, goes only to a pipe or a file
    algo_lib::EscapeTerm(_db.cmdline.term);
    bool raw = _db.cmdline.format == command_x2read_format_bin || _db.cmdline.format == command_x2read_format_trafmsg;
    vrfy(!(raw && isatty(1)), tempstr() << "x2read.bin_tty"
         << Keyval("comment", "-format:bin and -format:trafmsg write each record's bytes raw: pipe them to x2dump or redirect them to a file"));
    vrfy(_db.cmdline.watch.value != x2_Watchtype_ssim, tempstr() << "x2read.bad_watch"
         << Keyval("comment", "the rows of /sys/cmd are read as keys: /sys/cmd[<prefix>%] reads them, and /sys/cmd[<prefix>%]@.. follows them"));
    vrfy(lib_x2cli::IncRegxReadMaybe(_db.regx_inc, _db.cmdline.inc), tempstr() << "x2read.bad_inc"
         << Keyval("inc", _db.cmdline.inc)
         << Keyval("comment", lib_x2cli::IncRegxRemedy()));
    lib_x2cli::Init();
    lib_x2prot::LockFsid(lib_x2cli::_db.cmdline.fsid,_db.cmdline.fsid);
    bool shm = ch_N(_db.cmdline.proc) > 0;
    if (!shm) {
        // x2read is a data-plane client on the ext network.  -gw may list several gateways,
        // rotating on a lost connection, plus a policy word: home reads through a node that
        // receives the partition; -inorder keeps one gateway and reads home as lb.
        lib_x2cli::InstallGwList(_db.cmdline.gw, lib_x2cli::TlsQ(_db.cmdline.tlsconf), "0-0", "ext", _db.cmdline.inorder);
    }
    lib_x2cli::SetCred(_db.cmdline.user, _db.cmdline.r, _db.cmdline.token);
    if (command::stream_N(_db.cmdline) == 0) {
        // No positional args: read /public/anon, or under -watch cover
        // everything: every stream under the root for an eof or member watch,
        // and every metric for a metric watch.
        algo::cstring &dflt = command::stream_Alloc(_db.cmdline);
        if (_db.cmdline.watch.value == x2_Watchtype_metric) {
            dflt = "%";
        } else if (_db.cmdline.watch.value != 0) {
            dflt = "";
        } else {
            dflt = "/public/anon";
        }
    }
    if (_db.cmdline.format != command_x2read_format_ssim
        && _db.cmdline.format != command_x2read_format_human){
        _db.cmdline.q=true;// don't mix text and binary output
    }
    // Aggregate every stream arg into report.stream (comma-joined).
    {
        algo::tempstr names;
        algo::ListSep ls(",");
        ind_beg(command::x2read_stream_curs, n, _db.cmdline) {
            names << ls << n;
        }ind_end;
        _db.report.stream = names;
    }
    // report the installed rotation (resolved addresses), one string
    _db.report.gw = lib_x2cli::GwListStr();

    signal(SIGUSR1,Sig);
    signal(SIGTERM,Sig);

    // -hdronly asks for coordinates without bodies, so the header is all that arrives and must
    // print, or the read would show a blank line per record
    if (_db.cmdline.hdronly) {
        _db.cmdline.hdr = true;
    }

    // Configure lib_x2cli and bring up the connection.
    lib_x2cli::_db.cmdline.hb             = _db.cmdline.hb;
    lib_x2cli::_db.cmdline.hbtimeout      = _db.cmdline.hbtimeout;
    lib_x2cli::_db.cmdline.tlsconf_name   = _db.cmdline.tlsconf;
    lib_x2cli::_db.cmdline.test_sig       = _db.cmdline.test_sig;
    lib_x2cli::_db.cmdline.conn_timeout   = _db.cmdline.conn_timeout;
    lib_x2cli::_db.cmdline.conn_backoff   = _db.cmdline.conn_backoff;
    lib_x2cli::_db.cmdline.conn_max_retry = _db.cmdline.conn_max_retry;
    lib_x2cli::_db.cmdline.quiet          = _db.cmdline.q;
    lib_x2cli::_db.cmdline.procname       = "x2read";
    static int h_msg_ctx; // dummy ctx for hook_Set2
    lib_x2cli::h_msg_Set2(h_msg_ctx, MsgCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    // -inorder reads every stream as one order, so a record waiting for its schema holds back
    // every stream behind it
    lib_x2cli::_db.merged = _db.cmdline.inorder;
    lib_x2cli::BeginConnect(_db.cmdline.proc);
    lib_x2cli::SchemaInit(_db.cmdline.schema);

    // -proc set lib_ams::_db.proc_id (or lib_ams assigned the x2read-0-0 default), which
    // every request id carries (lib_x2cli::NextAppRequestId)
    if (ch_N(_db.cmdline.test_prmon)) {
        TestPrmon(_db.cmdline.test_prmon);
    }
    _db.report.id = tempstr() << lib_ams::_db.proc_id;

    // A gateway serves the metrics of its own node, so the library carries the
    // subscription to one gateway of each node of the set, and the feeds arrive
    // merged through MsgCb.
    if (_db.cmdline.watch.value == x2_Watchtype_metric) {
        lib_x2cli::SubscribeMetric(NextRequestId(), x2read::GetMetricRegx(), _db.cmdline.rate);
    }

    _db.start_time=algo::CurrUnTime();
    _db.last_report.time = _db.start_time;
    // The progress line prints on every kind of read, since a reader of this output may use it
    // as its clock and a watch on a quiet table would otherwise never wake it.
    if (_db.cmdline.progress > 0) {
        hook_Set0(_db.th_progress, ProgressReport);
        ThScheduleRecur(_db.th_progress, algo::ToSchedTime(x2read::_db.cmdline.progress));
    }
    MainLoop();

    if (_db.cmdline.report || _db.cmdline.progress > 0) {
        algo::Refurbish(_db.last_report);
        _db.last_report.time = _db.start_time;
        ProgressReport();
    }
}
