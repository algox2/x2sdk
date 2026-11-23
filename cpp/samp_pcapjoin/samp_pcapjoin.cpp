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
// Target: samp_pcapjoin (exe) -- Sample reader: joins two hosts' pcap captures into one record per request
// Exceptions: yes
// Source: cpp/samp_pcapjoin/samp_pcapjoin.cpp
//
// samp_pcapjoin joins a client's and a gateway's captures of one connection, rebuilt from
// x2.FileBlock streams, into one record per request: a match with all four times, or a miss
// when the other sightings came later than -window_ms of capture time.
// Every record is a function of the two captures alone, and a request times out against the
// merge clock, so a resumed reader writes what an uninterrupted one would.
// Without -proc the captures are pcap files cut into -block bytes, which replays fixtures.

#include "include/algo.h"
#include "include/samp_pcapjoin.h"

// -----------------------------------------------------------------------------

// Return the capture read at VANTAGE.
static samp_pcapjoin::FInput &InputOf(lib_snf::FVantage &vantage) {
    samp_pcapjoin::FInput *ret = NULL;
    ind_beg(samp_pcapjoin::_db_input_curs, input, samp_pcapjoin::_db) {
        if (input.p_vantage == &vantage) {
            ret = &input;
        }
    }ind_end;
    return *ret;
}

// True when the reader runs without a cluster, over two pcap files.
static bool ReplayQ() {
    return samp_pcapjoin::_db.cmdline.proc == "";
}

// Write result record MSG to the output stream, or as a stdout line without a cluster.
static void Emit(algo::ByteAry &msg) {
    ams::MsgHeader &hdr = *(ams::MsgHeader*)msg.ary_elems;
    if (ReplayQ()) {
        algo::cstring line;
        (void)ams::MsgHeaderMsgs_PrintMsg(line, hdr, hdr.length);
        prlog(line);
    } else {
        lib_x2cli::CkptEmit(samp_pcapjoin::_db.c_out, &hdr);
    }
}

// Return the gateway's end of CONN, the end at -port.
static ietf::Ipport GatewayEnd(lib_snf::Flow &conn) {
    return conn.dst.port == samp_pcapjoin::_db.cmdline.port ? conn.dst : conn.src;
}

// Return the client's end of CONN, the end not at -port.
static ietf::Ipport ClientEnd(lib_snf::Flow &conn) {
    return conn.dst.port == samp_pcapjoin::_db.cmdline.port ? conn.src : conn.dst;
}

// Write REQ as a match when all four times are known, else as a miss.  Sightings 0 to 3
// are t1 to t4.
static void ReqWrite(lib_snf::FReq &req) {
    u64 t1 = lib_snf::ts_qFind(req, 0);
    u64 t2 = lib_snf::ts_qFind(req, 1);
    u64 t3 = lib_snf::ts_qFind(req, 2);
    u64 t4 = lib_snf::ts_qFind(req, 3);
    bool match = t1 && t2 && t3 && t4;
    i64 rtt_ns = i64(t4) - i64(t1);
    i64 svc_ns = i64(t3) - i64(t2);
    i64 offset_ns = ((i64(t2) - i64(t1)) + (i64(t3) - i64(t4))) / 2;
    ietf::Ipport client = ClientEnd(req.req.conn);
    ietf::Ipport gateway = GatewayEnd(req.req.conn);
    algo::ByteAry msg;
    samp_pcapjoin::_db.trace.n_match += match;
    samp_pcapjoin::_db.trace.n_miss += !match;
    if (match) {
        samp_pcapjoin::SampPcapjoinMatchMsg_FmtByteAry(msg, client, gateway, req.req.pos, t1, t2, t3, t4, rtt_ns, svc_ns, offset_ns);
    } else {
        samp_pcapjoin::SampPcapjoinMissMsg_FmtByteAry(msg, client, gateway, req.req.pos, t1, t2, t3, t4);
    }
    Emit(msg);
}

// Hook: write a request lib_snf expires as a miss.  lib_snf deletes it.
static void ReqExpireCb(int &, lib_snf::FReq &req) {
    ReqWrite(req);
}

// Write a miss for every request whose sightings can no longer arrive.  A request ages
// against the merge clock, but no further than the oldest message either capture may still
// hand over (see lib_snf's HeldTs), or a late sighting would open a second request.
static void ReqRetire() {
    u64 bound = samp_pcapjoin::_db.clock;
    ind_beg(samp_pcapjoin::_db_input_curs, input, samp_pcapjoin::_db) {
        bound = u64_Min(bound, lib_snf::HeldTs(*input.p_vantage));
    }ind_end;
    lib_snf::ReqRetire(bound, u64(samp_pcapjoin::_db.cmdline.window_ms) * 1000000);
}

// Record sighting ISIGHT of request KEY at TS_NS; the fourth to arrive writes a match.  A
// repeated sighting keeps the first.
static void SightingAdd(lib_snf::Reqkey &key, int isight, u64 ts_ns) {
    lib_snf::FReq *req = lib_snf::ind_req_Find(key);
    if (!req) {
        req = lib_snf::ReqNew(key, ts_ns);
    }
    lib_snf::ReqSee(*req, isight, ts_ns);
    if (lib_snf::ts_qFind(*req, 0) && lib_snf::ts_qFind(*req, 1) && lib_snf::ts_qFind(*req, 2) && lib_snf::ts_qFind(*req, 3)) {
        ReqWrite(*req);
        lib_snf::req_Delete(*req);
    }
}

// Hook: take the x2 message lib_snf completed on FLOW.  A publish and an ack are sightings
// of their request, keyed the same at both captures; other messages are ignored.  The key is
// the two endpoints, lowest first, the stream and the request id, so a NAT between the hosts
// would change the key one capture sees and pair nothing.
static void MsgCb(int &, lib_snf::FFlow &flow) {
    samp_pcapjoin::FInput &input = InputOf(*flow.p_vantage);
    ams::MsgHeader &hdr = *(ams::MsgHeader*)lib_snf::_db.cur_msg.elems;
    x2::UGPubMsg *pub = x2::UGPubMsg_Castdown(hdr);
    x2::GUAckMsg *ack = x2::GUAckMsg_Castdown(hdr);
    lib_snf::Reqkey key;
    key.kind = lib_snf_Reqkey_kind_x2_ack;
    key.conn = flow.p_conn->conn;
    key.stream = pub ? x2::StreamOf(pub->stream_id).value : ack ? x2::StreamOf(ack->stream_id).value : 0;
    key.pos = pub ? pub->request_id.value : ack ? ack->request_id.value : 0;
    int isight = pub ? (input.gateway ? 1 : 0) : (input.gateway ? 2 : 3);
    if (pub || ack) {
        SightingAdd(key, isight, lib_snf::_db.cur_ts_ns);
    }
}

// -----------------------------------------------------------------------------

// Put INPUT on the merge heap at the capture time of its head record, or take it off when
// it holds none.
static void HeadUpdate(samp_pcapjoin::FInput &input) {
    lib_snf::FVantage &vantage = *input.p_vantage;
    ietf::Pcaprec *rec = lib_snf::PcapHead(vantage);
    samp_pcapjoin::bh_input_Remove(input);
    if (rec) {
        input.head_ts = lib_snf::PcapTs(vantage, *rec);
        samp_pcapjoin::bh_input_Insert(input);
    }
}

// True when some capture holds a whole record and every capture that may still deliver
// bytes holds one too.
static bool MergeReadyQ() {
    bool ret = samp_pcapjoin::bh_input_N() > 0;
    ind_beg(samp_pcapjoin::_db_input_curs, input, samp_pcapjoin::_db) {
        ret = ret && (input.ended || samp_pcapjoin::bh_input_InBheapQ(input));
    }ind_end;
    return ret;
}

// Pause every capture holding a whole record and resume the rest: the capture the merge
// waits on holds none, and fetching the others would only fill memory.
static void PauseUpdate() {
    if (!ReplayQ()) {
        ind_beg(samp_pcapjoin::_db_input_curs, input, samp_pcapjoin::_db) {
            lib_x2cli::CkptInputPause(*input.p_stream, samp_pcapjoin::bh_input_InBheapQ(input));
        }ind_end;
    }
}

// Write snapshot record MSG to the snapshot stream, or without a cluster to the -resume_at buffer.
static void SnapAdd(algo::ByteAry &msg) {
    if (ReplayQ()) {
        ary_Addary(samp_pcapjoin::_db.resumebuf, ary_Getary(msg));
    } else {
        lib_x2cli::CkptPublishSnap((ams::MsgHeader*)msg.ary_elems);
    }
}

// Take snapshot record MSG: a piece of a capture's lib_snf state, or an open request.
static void SnapIn(ams::MsgHeader &msg) {
    ams::SampPcapjoinStateMsg *state = ams::SampPcapjoinStateMsg_Castdown(msg);
    ams::SampPcapjoinPairMsg *pairmsg = ams::SampPcapjoinPairMsg_Castdown(msg);
    if (state) {
        samp_pcapjoin::FInput &input = samp_pcapjoin::input_qFind(state->gateway ? 1 : 0);
        ary_Addary(input.snap, ams::data_Getary(*state));
        input.offset = state->offset;
    } else if (pairmsg) {
        lib_snf::Reqkey key;
        key.kind = lib_snf_Reqkey_kind_x2_ack;
        key.conn.src = pairmsg->client < pairmsg->gateway ? pairmsg->client : pairmsg->gateway;
        key.conn.dst = pairmsg->client < pairmsg->gateway ? pairmsg->gateway : pairmsg->client;
        key.stream = pairmsg->stream;
        key.pos = pairmsg->request_id;
        lib_snf::FReq &req = *lib_snf::ReqNew(key, pairmsg->opened);
        lib_snf::ReqSee(req, 0, pairmsg->t1);
        lib_snf::ReqSee(req, 1, pairmsg->t2);
        lib_snf::ReqSee(req, 2, pairmsg->t3);
        lib_snf::ReqSee(req, 3, pairmsg->t4);
    }
}

// Give INPUT a fresh vantage, deleting its old one and everything lib_snf held there.
static void VantageNew(samp_pcapjoin::FInput &input) {
    if (input.p_vantage) {
        lib_snf::vantage_Delete(*input.p_vantage);
    }
    lib_snf::FVantage &vantage = lib_snf::vantage_Alloc();
    vrfy_(lib_snf::vantage_XrefMaybe(vantage));
    input.p_vantage = &vantage;
}

// Restore into lib_snf the state of each capture's snapshot pieces once all have arrived.
// The first block and the first checkpoint both need it, so both call this.
static void RestoreMaybe() {
    ind_beg(samp_pcapjoin::_db_input_curs, input, samp_pcapjoin::_db) if (ary_N(input.snap) > 0) {
        VantageNew(input);
        i64 nread = lib_snf::SnapRead(*input.p_vantage, ary_Getary(input.snap));
        vrfy(nread == ary_N(input.snap), tempstr() << "samp_pcapjoin.snap_bad"
             << Keyval("nread", nread)
             << Keyval("nsnap", ary_N(input.snap)));
        ary_RemoveAll(input.snap);
        HeadUpdate(input);
    }ind_end;
}

// Write each capture's lib_snf state and every open request as a snapshot.  Restore pending
// pieces first, or the snapshot would pair restored offsets with no capture bytes.
static void SnapWriteAll() {
    RestoreMaybe();
    ind_beg(samp_pcapjoin::_db_input_curs, input, samp_pcapjoin::_db) {
        algo::ByteAry blob;
        lib_snf::SnapWrite(*input.p_vantage, blob);
        for (i64 off = 0; off < ary_N(blob); off += 60000) {
            algo::ByteAry msg;
            algo::memptr piece = algo::FirstN(algo::RestFrom(ary_Getary(blob), off), 60000);
            samp_pcapjoin::SampPcapjoinStateMsg_FmtByteAry(msg, input.gateway, input.offset, piece);
            SnapAdd(msg);
        }
    }ind_end;
    ind_beg(lib_snf::_db_bh_req_curs, req, lib_snf::_db) {
        algo::ByteAry msg;
        samp_pcapjoin::SampPcapjoinPairMsg_FmtByteAry(msg, ClientEnd(req.req.conn), GatewayEnd(req.req.conn), req.req.pos, req.age.opened
                                                      , lib_snf::ts_qFind(req, 0), lib_snf::ts_qFind(req, 1), lib_snf::ts_qFind(req, 2), lib_snf::ts_qFind(req, 3)
                                                      , req.req.stream);
        SnapAdd(msg);
    }ind_end;
}

// Without a cluster, after -resume_at merged frames, snapshot, forget the state and restore
// from the snapshot, as a reader killed there and resumed would.
static void ResumeMaybe() {
    if (ReplayQ() && samp_pcapjoin::_db.nframe == samp_pcapjoin::_db.cmdline.resume_at) {
        ary_RemoveAll(samp_pcapjoin::_db.resumebuf);
        SnapWriteAll();
        ind_beg(samp_pcapjoin::_db_input_curs, input, samp_pcapjoin::_db) {
            samp_pcapjoin::bh_input_Remove(input);
            VantageNew(input);
        }ind_end;
        while (lib_snf::FReq *req = lib_snf::bh_req_First()) {
            lib_snf::req_Delete(*req);
        }
        ind_beg(ams::MsgHeader_curs, msg, ary_Getary(samp_pcapjoin::_db.resumebuf)) {
            SnapIn(*msg);
        }ind_end;
        RestoreMaybe();
        prlog("samp_pcapjoin.resume"
              << Keyval("nframe", samp_pcapjoin::_db.nframe)
              << Keyval("nsnap", ary_N(samp_pcapjoin::_db.resumebuf)));
    }
}

// Take records from the two captures in capture-time order while the merge may, moving the
// merge clock and timing out passed requests.
static void Merge() {
    while (MergeReadyQ()) {
        samp_pcapjoin::FInput &input = *samp_pcapjoin::bh_input_First();
        samp_pcapjoin::_db.clock = input.head_ts;
        lib_snf::PcapTake(*input.p_vantage);
        samp_pcapjoin::_db.nframe++;
        ReqRetire();
        HeadUpdate(input);
        ResumeMaybe();
    }
    PauseUpdate();
}

// Take BYTES, the block of INPUT's capture file at OFFSET, and merge what it completes.  Blocks
// arrive in file order; any other OFFSET means the stream skipped or repeated part of the file.
static void BlockIn(samp_pcapjoin::FInput &input, u64 offset, algo::memptr bytes) {
    vrfy(offset == input.offset, tempstr() << "samp_pcapjoin.block_bad"
         << Keyval("gateway", input.gateway)
         << Keyval("offset", offset)
         << Keyval("expect", input.offset)
         << Keyval("comment", "blocks must arrive in file order"));
    lib_snf::PcapAppend(*input.p_vantage, bytes);
    input.offset += u64(elems_N(bytes));
    HeadUpdate(input);
    Merge();
}

// -----------------------------------------------------------------------------

// h_ckpt_state hook: take one record of the snapshot a predecessor wrote.
static void CkptStateCb(samp_pcapjoin::FDb &, ams::MsgHeader &msg) {
    SnapIn(msg);
}

// h_ckpt_snap hook: write the reader's state as this checkpoint's snapshot.
static void CkptSnapCb(samp_pcapjoin::FDb &, lib_x2cli::FCkptstream &) {
    SnapWriteAll();
}

// h_ckpt_input hook: take one block MSG of either capture and checkpoint every -ckpt_every
// input positions over both captures.  The cut restores positions, so a twin and a restarted
// joiner checkpoint at the same block and write the same snapshot at the same place on their
// shared state stream; a count of blocks read would restart at 0 and misplace the snapshot.
static void CkptInputCb(samp_pcapjoin::FDb &db, ams::MsgHeader &msg) {
    RestoreMaybe();
    x2::FileBlock *block = x2::FileBlock_Castdown(msg);
    lib_x2cli::FCkptstream *stream = lib_x2cli::_db.c_ckpt->c_cur;
    samp_pcapjoin::FInput &input = samp_pcapjoin::input_qFind(stream == samp_pcapjoin::input_qFind(1).p_stream ? 1 : 0);
    u64 pos = samp_pcapjoin::input_qFind(0).p_stream->resume.value + samp_pcapjoin::input_qFind(1).p_stream->resume.value;
    if (block) {
        BlockIn(input, block->offset, algo::memptr((u8*)payload_Getary(*block).elems, payload_Getary(*block).n_elems));
    }
    if (block && db.cmdline.ckpt_every > 0 && pos % db.cmdline.ckpt_every == 0) {
        lib_x2cli::CkptNow();
    }
}

// h_auth_ok hook: resume, which for a checkpointing reader is one call.
static void AuthOkCb() {
    lib_x2cli::CkptBegin();
}

// Read the pcap file PATH whole into INPUT, for a replay to cut into blocks.
static void FileLoad(samp_pcapjoin::FInput &input, algo::strptr path) {
    algo_lib::MmapFile file;
    vrfy(algo_lib::MmapFile_Load(file, path), tempstr() << "samp_pcapjoin.open"
         << Keyval("path", path)
         << Keyval("errno", strerror(errno)));
    ary_Addary(input.file, file.map.mem);
}

// Without a cluster, feed -block byte blocks of each pcap file to the merge until both are
// read, then write every open request as a miss and print the counters.
static void Replay() {
    bool more = true;
    while (more) {
        more = false;
        ind_beg(samp_pcapjoin::_db_input_curs, input, samp_pcapjoin::_db) {
            i64 left = ary_N(input.file) - i64(input.offset);
            i64 n = i64_Min(left, samp_pcapjoin::_db.cmdline.block);
            bool feed = !input.ended && !samp_pcapjoin::bh_input_InBheapQ(input);
            if (feed && n > 0) {
                BlockIn(input, input.offset, algo::memptr(input.file.ary_elems + input.offset, n));
            } else if (feed) {
                input.ended = true;
                Merge();
            }
            more = more || !input.ended;
        }ind_end;
    }
    ind_beg(samp_pcapjoin::_db_input_curs, input, samp_pcapjoin::_db) {
        lib_snf::FlowDrainAll(*input.p_vantage);
    }ind_end;
    while (lib_snf::FReq *req = lib_snf::bh_req_First()) {
        ReqWrite(*req);
        lib_snf::req_Delete(*req);
    }
    prlog(samp_pcapjoin::_db.trace);
}

// Join the client capture -a and the gateway capture -b into one record per request.  With
// -proc they are x2.FileBlock streams joined into -out; without it they are pcap files.
void samp_pcapjoin::Main() {
    command::samp_pcapjoin &cmd = _db.cmdline;
    vrfy(cmd.a != "" && cmd.b != "", "samp_pcapjoin.input: name the client's capture with -a and the gateway's with -b");
    lib_snf::FFraming &framing = lib_snf::framing_Alloc();
    framing.framing = "x2";
    framing.ams = true;
    framing.maxframe = cmd.maxframe;
    framing.armed = true;
    vrfy_(lib_snf::framing_XrefMaybe(framing));
    lib_snf::FSrvport &srvport = lib_snf::srvport_Alloc();
    srvport.srvport = cmd.port;
    srvport.p_framing = &framing;
    vrfy_(lib_snf::srvport_XrefMaybe(srvport));
    static int hook_ctx;
    lib_snf::h_msg_Set2(hook_ctx, MsgCb);
    lib_snf::h_req_expire_Set2(hook_ctx, ReqExpireCb);
    for (int i = 0; i < 2; i++) {
        samp_pcapjoin::FInput &input = input_Alloc();
        input.gateway = i == 1;
        vrfy_(input_XrefMaybe(input));
        VantageNew(input);
    }
    if (ReplayQ()) {
        FileLoad(input_qFind(0), cmd.a);
        FileLoad(input_qFind(1), cmd.b);
        Replay();
    } else {
        lib_x2cli::Init();
        lib_x2cli::_db.cmdline.procname = "samp_pcapjoin";
        lib_x2cli::_db.cmdline.quiet = true;
        lib_x2cli::CkptInit(cmd.cut, cmd.snap);
        samp_pcapjoin::_db.c_out = ch_N(cmd.out) > 0 ? &lib_x2cli::CkptAddOutput(cmd.out) : NULL;
        input_qFind(0).p_stream = &lib_x2cli::CkptAddInput(cmd.a);
        input_qFind(1).p_stream = &lib_x2cli::CkptAddInput(cmd.b);
        input_qFind(0).p_stream->fetch_max = cmd.fetch;
        input_qFind(1).p_stream->fetch_max = cmd.fetch;
        lib_x2cli::h_ckpt_state_Set2(_db, CkptStateCb);
        lib_x2cli::h_ckpt_input_Set2(_db, CkptInputCb);
        lib_x2cli::h_ckpt_snap_Set2(_db, CkptSnapCb);
        lib_x2cli::h_auth_ok_Set0(AuthOkCb);
        lib_x2cli::BeginConnect(cmd.proc);
        lib_ams::MetricStdEnable(&_db.trace, tempstr() << _db.trace);
        lib_ams::TracefldToMetric(&lib_x2cli::_db.trace, tempstr() << lib_x2cli::_db.trace);
        lib_ams::TracefldToMetric(&lib_snf::_db.trace, tempstr() << lib_snf::_db.trace);
        samp_pcapjoin::MainLoop();
    }
}
