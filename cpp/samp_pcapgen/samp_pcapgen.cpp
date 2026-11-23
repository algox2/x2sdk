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
// Target: samp_pcapgen (exe) -- Sample: one host's pcap capture of a seeded synthetic x2 exchange
// Exceptions: yes
// Source: cpp/samp_pcapgen/samp_pcapgen.cpp
//
// Picture a client at 10.0.0.5 publishing to an x2 gateway at 10.0.0.9:8850, each host
// running tcpdump.  This program writes what one of the two captures would hold, without a
// network: -side:client writes the client's, -side:gateway the gateway's.  Both draw the same
// exchange from -seed, so two hosts with one seed write the two halves of one conversation.
// Each request is a publish carrying one record, answered by an ack.  The publish leaves the
// client at t1 by the client's clock and reaches the gateway 40us later, at t2 by the
// gateway's clock, which reads -offset_ns ahead.  The gateway answers after a service time of
// 50us to 950us, at t3, and the ack reaches the client 40us later, at t4.  A publish that
// -drop_pct says the gateway's capture misses appears in the client's capture alone, with no
// ack.
// With -t0_ms:0 the first request is sent now and each frame is written to -out as the clock
// reaches its capture time, as a live capture grows.  With a time given, the whole capture of
// -nreq requests is written at once, which makes fixtures.

#include "include/algo.h"
#include "include/samp_pcapgen.h"

// -----------------------------------------------------------------------------

// Return the next draw of the generator both hosts share, and advance it.  Every request takes
// the same number of draws on either side, so the sides stay in step.
static u64 Draw() {
    samp_pcapgen::_db.rng += 0x9e3779b97f4a7c15ULL;
    u64 z = samp_pcapgen::_db.rng;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

// Return the client clock time, in ns, at which request IREQ is sent.
static u64 SendTime(u64 ireq) {
    return samp_pcapgen::_db.t0_ns + u64(double(ireq) * 1e9 / samp_pcapgen::_db.cmdline.rate);
}

// Queue a frame of this host's capture: KIND of request IREQ, captured at TS_NS by this
// host's clock.  CLIENT_SEQ and NBODY describe a publish: the tcp seq of its first byte and
// the bytes of its record.
static void FrameAdd(u64 ts_ns, u64 ireq, u8 kind, u32 client_seq, u32 nbody) {
    samp_pcapgen::FFrame &frame = samp_pcapgen::frame_Alloc();
    frame.key.ts_ns = ts_ns;
    frame.key.ireq = ireq;
    frame.key.kind = kind;
    frame.client_seq = client_seq;
    frame.nbody = nbody;
    vrfy_(samp_pcapgen::frame_XrefMaybe(frame));
}

// Queue the two SYNs that open the connection, 1ms before the first request.  Each host sees
// its own SYN leave and the other's arrive 40us later.
static void ConnOpen() {
    u64 t_syn = samp_pcapgen::_db.t0_ns - 1000000;
    u64 owd = 40000;
    i64 offset = samp_pcapgen::_db.cmdline.offset_ns;
    bool gateway = samp_pcapgen::_db.gateway;
    u64 ts_client = gateway ? u64(i64(t_syn + owd) + offset) : t_syn;
    u64 ts_gateway = gateway ? u64(i64(t_syn + owd) + offset) : t_syn + 2 * owd;
    FrameAdd(ts_client, 0, samp_pcapgen_Framekey_kind_syn_client, 0, 0);
    FrameAdd(ts_gateway, 0, samp_pcapgen_Framekey_kind_syn_gateway, 0, 0);
}

// Draw the next request and queue the frames this host captures of it.  The client's capture
// holds the publish at t1 and the ack at t4; the gateway's holds the publish at t2 and the ack
// at t3.  A dropped publish leaves only the client's t1.  The client's tcp seq advances by
// every publish, dropped or not, so a drop leaves a gap in the gateway's capture of the flow.
static void ReqDraw() {
    u64 ireq = samp_pcapgen::_db.ireq;
    u64 owd = 40000;
    i64 offset = samp_pcapgen::_db.cmdline.offset_ns;
    u64 svc = 50000 + Draw() % 900000;
    u32 nbody = u32(16 + Draw() % 185);
    bool drop = double(Draw() % 1000000) / 10000.0 < samp_pcapgen::_db.cmdline.drop_pct;
    u64 t1 = SendTime(ireq);
    u64 t2 = u64(i64(t1 + owd) + offset);
    u64 t3 = t2 + svc;
    u64 t4 = u64(i64(t3) - offset) + owd;
    u32 client_seq = samp_pcapgen::_db.client_seq;
    samp_pcapgen::_db.client_seq += u32(sizeof(x2::UGPubMsg) + sizeof(x2::RawMsg) + nbody);
    bool gateway = samp_pcapgen::_db.gateway;
    if (!gateway || !drop) {
        FrameAdd(gateway ? t2 : t1, ireq, samp_pcapgen_Framekey_kind_pub, client_seq, nbody);
    }
    if (!drop) {
        FrameAdd(gateway ? t3 : t4, ireq, samp_pcapgen_Framekey_kind_ack, 0, 0);
    }
    samp_pcapgen::_db.ireq++;
}

// Append FRAME to the capture bytes waiting to be written, and delete it.  An ack takes the
// gateway flow's next tcp seq here, since the gateway sends acks in the order this host
// writes them.
static void FrameWrite(samp_pcapgen::FFrame &frame) {
    ietf::Ipport client(ietf::Ipv4(0x0a000005), 51022);
    ietf::Ipport gateway(ietf::Ipv4(0x0a000009), 8850);
    x2::StreamId stream_id;
    x2::part_Set(stream_id, 0);
    x2::stream_Set(stream_id, 5);
    u8 kind = frame.key.kind;
    u64 ireq = frame.key.ireq;
    bool from_client = kind == samp_pcapgen_Framekey_kind_syn_client || kind == samp_pcapgen_Framekey_kind_pub;
    bool syn = kind == samp_pcapgen_Framekey_kind_syn_client || kind == samp_pcapgen_Framekey_kind_syn_gateway;
    u32 seq = samp_pcapgen::_db.gateway_seq;
    algo::cstring payload;
    if (kind == samp_pcapgen_Framekey_kind_syn_client) {
        seq = 999;
    } else if (kind == samp_pcapgen_Framekey_kind_syn_gateway) {
        seq = 1999;
    } else if (kind == samp_pcapgen_Framekey_kind_pub) {
        x2::UGPubMsg pub;
        pub.request_id.value = ireq + 1;
        pub.stream_id = stream_id;
        x2::RawMsg rec;
        rec.length = u32(sizeof(rec) + frame.nbody);
        pub.length = u32(sizeof(pub)) + rec.length;
        payload << algo::strptr((char*)&pub, sizeof(pub)) << algo::strptr((char*)&rec, sizeof(rec));
        for (u32 i = 0; i < frame.nbody; i++) {
            payload << char('a' + (ireq + i) % 26);
        }
        seq = frame.client_seq;
    } else {
        x2::GUAckMsg ack;
        ack.request_id.value = ireq + 1;
        ack.stream_id = stream_id;
        ack.beg_seq = ireq;
        ack.end_seq = ireq + 1;
        payload << algo::strptr((char*)&ack, sizeof(ack));
        samp_pcapgen::_db.gateway_seq += u32(sizeof(ack));
    }
    lib_snf::PcapSegmentWrite(samp_pcapgen::_db.out, from_client ? client : gateway, from_client ? gateway : client, seq, syn, payload, frame.key.ts_ns);
    samp_pcapgen::frame_Delete(frame);
}

// Write the capture bytes built so far to -out.
static void OutFlush() {
    algo::cstring &out = samp_pcapgen::_db.out;
    vrfy(algo::WriteFile(samp_pcapgen::_db.out_fd, (u8*)out.ch_elems, out.ch_n), tempstr() << "samp_pcapgen.write"
         << Keyval("out", samp_pcapgen::_db.cmdline.out)
         << Keyval("errno", strerror(errno)));
    ch_RemoveAll(out);
}

// True when every request -nreq asks for has been drawn and written.
static bool DoneQ() {
    u64 nreq = samp_pcapgen::_db.cmdline.nreq;
    return nreq != 0 && samp_pcapgen::_db.ireq == nreq && samp_pcapgen::bh_frame_EmptyQ();
}

// Draw the requests sent up to 10ms past NOW, a client clock time in ns, and write every
// frame whose capture time NOW has reached.  The gateway's frames carry its own clock, so
// each is written when the client clock reaches its time less the offset.  A frame of an
// undrawn request is captured no earlier than its send time, so the 10ms horizon leaves no
// due frame unwritten.  A live capture calls this with the clock and a fixture once with the
// largest time, so both write the same frames from one -seed.
static void WriteUpTo(i64 now) {
    i64 side_offset = samp_pcapgen::_db.gateway ? samp_pcapgen::_db.cmdline.offset_ns : 0;
    u64 nreq = samp_pcapgen::_db.cmdline.nreq;
    while ((nreq == 0 || samp_pcapgen::_db.ireq < nreq) && i64(SendTime(samp_pcapgen::_db.ireq)) - 10000000 <= now) {
        ReqDraw();
    }
    while (samp_pcapgen::bh_frame_First() && i64(samp_pcapgen::bh_frame_First()->key.ts_ns) - side_offset <= now) {
        FrameWrite(*samp_pcapgen::bh_frame_First());
    }
    OutFlush();
}

// Step: write what the clock has reached, and exit once -nreq requests are written.
void samp_pcapgen::pcapgen_write_Step() {
    WriteUpTo(algo::CurrUnTime().value);
    if (DoneQ()) {
        algo_lib::ReqExitMainLoop();
    }
}

// Write one host's capture of the synthetic exchange to -out.
void samp_pcapgen::Main() {
    vrfy(_db.cmdline.side == "client" || _db.cmdline.side == "gateway", tempstr() << "samp_pcapgen.side"
         << Keyval("side", _db.cmdline.side)
         << Keyval("comment", "client or gateway"));
    vrfy(_db.cmdline.rate > 0, "samp_pcapgen.rate: the rate must be positive");
    _db.gateway = _db.cmdline.side == "gateway";
    _db.live = _db.cmdline.t0_ms == 0;
    vrfy(_db.live || _db.cmdline.nreq > 0, "samp_pcapgen.nreq: a capture written at once needs -nreq");
    _db.t0_ns = _db.live ? u64(algo::CurrUnTime().value) + 1000000 : u64(_db.cmdline.t0_ms) * 1000000;
    _db.rng = _db.cmdline.seed;
    _db.out_fd = algo::OpenWrite(_db.cmdline.out, algo_FileFlags__throw);
    lib_snf::PcapHdrWrite(_db.out);
    ConnOpen();
    if (_db.live) {
        _db.pcapgen_write = true;
        samp_pcapgen::MainLoop();
    } else {
        WriteUpTo(INT64_MAX);
    }
}
