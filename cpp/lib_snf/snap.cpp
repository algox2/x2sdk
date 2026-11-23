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
// Target: lib_snf (lib) -- Captured frames to tcp flows and whole messages, per vantage
// Exceptions: yes
// Source: cpp/lib_snf/snap.cpp
//
// -----------------------------------------------------------------------------
// A reader that checkpoints saves what lib_snf holds for each vantage it reads: the
// capture bytes not yet taken, and every connection's flows with the bytes, marks and
// out-of-order frames they hold.  SnapWrite lays one vantage out as a byte blob, a
// SnapVantage with its capture bytes, then each connection as a SnapConn followed by its
// flows, each a SnapFlow followed by its bytes, marks and held frames.  SnapRead builds
// the same state from it in a fresh vantage.  The reader stores the blob however its
// snapshot is written.

#include "include/algo.h"
#include "include/lib_snf.h"

// Append the SIZE bytes at PTR to OUT.
static void BlobAdd(algo::ByteAry &out, const void *ptr, i64 size) {
    ary_Addary(out, algo::memptr((u8*)ptr, size));
}

// Return the SIZE bytes at offset OFF of BLOB, and move OFF past them.  A blob shorter
// than it says it holds throws.
static u8 *BlobTake(algo::memptr blob, i64 &off, i64 size) {
    vrfy(size >= 0 && off + size <= elems_N(blob), tempstr() << "lib_snf.snap_bad"
         << Keyval("off", off)
         << Keyval("size", size)
         << Keyval("comment", "the snapshot ends inside a record"));
    u8 *ret = blob.elems + off;
    off += size;
    return ret;
}

// Append to OUT the state lib_snf holds for VANTAGE, as a blob SnapRead takes.
void lib_snf::SnapWrite(lib_snf::FVantage &vantage, algo::ByteAry &out) {
    algo::memptr pcap = algo::RestFrom(ary_Getary(vantage.pcap), vantage.pcap_off);
    lib_snf::SnapVantage snap_vantage;
    snap_vantage.ts_frame = vantage.ts_frame;
    snap_vantage.nframe = vantage.nframe;
    snap_vantage.linktype = vantage.linktype;
    snap_vantage.pcap_hdr = vantage.pcap_hdr;
    snap_vantage.pcap_nsec = vantage.pcap_nsec;
    snap_vantage.npcap = u32(elems_N(pcap));
    snap_vantage.nconn = u32(zd_conn_N(vantage));
    BlobAdd(out, &snap_vantage, sizeof(snap_vantage));
    BlobAdd(out, pcap.elems, elems_N(pcap));
    ind_beg(lib_snf::vantage_zd_conn_curs, conn, vantage) {
        lib_snf::SnapConn snap_conn;
        snap_conn.conn = conn.conn;
        snap_conn.ts_ns = conn.ts_ns;
        snap_conn.srvport = ind_srvport_Find(conn.conn.dst.port) ? conn.conn.dst.port : conn.conn.src.port;
        snap_conn.nflow = u32(zd_flow_N(conn));
        BlobAdd(out, &snap_conn, sizeof(snap_conn));
        ind_beg(lib_snf::conn_zd_flow_curs, flow, conn) {
            lib_snf::SnapFlow snap_flow;
            snap_flow.flow = flow.flow;
            snap_flow.request = flow.request;
            snap_flow.next_seq = flow.next_seq;
            snap_flow.nvalid = flow.nvalid;
            snap_flow.nbuf = u32(buf_N(flow));
            snap_flow.nmark = u32(mark_N(flow));
            snap_flow.nframe = u32(bh_frame_N(flow));
            BlobAdd(out, &snap_flow, sizeof(snap_flow));
            BlobAdd(out, buf_Getary(flow).elems, buf_N(flow));
            BlobAdd(out, mark_Getary(flow).elems, mark_N(flow) * ssizeof(lib_snf::Mark));
            ind_beg(lib_snf::flow_zd_frame_curs, frame, flow) {
                lib_snf::SnapFrame snap_frame;
                snap_frame.seq = frame.seq;
                snap_frame.ts_ns = frame.ts_ns;
                snap_frame.ts_hw = frame.ts_hw;
                snap_frame.npayload = u32(payload_N(frame));
                BlobAdd(out, &snap_frame, sizeof(snap_frame));
                BlobAdd(out, payload_Getary(frame).elems, payload_N(frame));
            }ind_end;
        }ind_end;
    }ind_end;
}

// Build in VANTAGE, which holds nothing yet, the state BLOB describes, as SnapWrite wrote
// it.  Each connection is decoded as the framing its server port names now, so the app
// sets up its framings and server ports before it restores.  The blob opens with the
// version of its layout, and a blob of another version throws.  Return the bytes of BLOB
// the vantage took.
i64 lib_snf::SnapRead(lib_snf::FVantage &vantage, algo::memptr blob) {
    vrfy(zd_conn_EmptyQ(vantage) && ary_N(vantage.pcap) == 0, "lib_snf.snap_bad: a snapshot is restored into a fresh vantage");
    i64 off = 0;
    lib_snf::SnapVantage &snap_vantage = *(lib_snf::SnapVantage*)BlobTake(blob, off, ssizeof(lib_snf::SnapVantage));
    u32 expect = lib_snf::SnapVantage().version;
    vrfy(snap_vantage.version == expect, tempstr() << "lib_snf.snap_version"
         << Keyval("version", snap_vantage.version)
         << Keyval("expect", expect)
         << Keyval("comment", "the snapshot was written by a build with another layout"));
    vantage.ts_frame = snap_vantage.ts_frame;
    vantage.nframe = snap_vantage.nframe;
    vantage.linktype = snap_vantage.linktype;
    vantage.pcap_hdr = snap_vantage.pcap_hdr;
    vantage.pcap_nsec = snap_vantage.pcap_nsec;
    ary_Addary(vantage.pcap, algo::memptr(BlobTake(blob, off, snap_vantage.npcap), snap_vantage.npcap));
    vantage.pcap_off = 0;
    for (u32 iconn = 0; iconn < snap_vantage.nconn; iconn++) {
        lib_snf::SnapConn &snap_conn = *(lib_snf::SnapConn*)BlobTake(blob, off, ssizeof(lib_snf::SnapConn));
        lib_snf::FSrvport *srvport = ind_srvport_Find(snap_conn.srvport);
        vrfy(srvport, tempstr() << "lib_snf.snap_bad"
             << Keyval("srvport", snap_conn.srvport)
             << Keyval("comment", "the snapshot names a server port the app did not set up"));
        lib_snf::FConn &conn = conn_Alloc();
        conn.conn = snap_conn.conn;
        conn.ts_ns = snap_conn.ts_ns;
        conn.p_framing = srvport->p_framing;
        conn.p_vantage = &vantage;
        vrfy_(conn_XrefMaybe(conn));
        for (u32 iflow = 0; iflow < snap_conn.nflow; iflow++) {
            lib_snf::SnapFlow &snap_flow = *(lib_snf::SnapFlow*)BlobTake(blob, off, ssizeof(lib_snf::SnapFlow));
            lib_snf::FFlow &flow = flow_Alloc();
            flow.flow = snap_flow.flow;
            flow.p_conn = &conn;
            flow.p_vantage = &vantage;
            flow.request = snap_flow.request;
            flow.next_seq = snap_flow.next_seq;
            flow.nvalid = snap_flow.nvalid;
            buf_Addary(flow, algo::memptr(BlobTake(blob, off, snap_flow.nbuf), snap_flow.nbuf));
            i64 nmark_bytes = i64(snap_flow.nmark) * ssizeof(lib_snf::Mark);
            lib_snf::Mark *marks = (lib_snf::Mark*)BlobTake(blob, off, nmark_bytes);
            mark_Addary(flow, algo::aryptr<lib_snf::Mark>(marks, snap_flow.nmark));
            vrfy_(flow_XrefMaybe(flow));
            for (u32 iframe = 0; iframe < snap_flow.nframe; iframe++) {
                lib_snf::SnapFrame &snap_frame = *(lib_snf::SnapFrame*)BlobTake(blob, off, ssizeof(lib_snf::SnapFrame));
                lib_snf::FFrame &frame = frame_Alloc();
                frame.p_flow = &flow;
                frame.seq = snap_frame.seq;
                frame.ts_ns = snap_frame.ts_ns;
                frame.ts_hw = snap_frame.ts_hw;
                payload_Addary(frame, algo::memptr(BlobTake(blob, off, snap_frame.npayload), snap_frame.npayload));
                vrfy_(frame_XrefMaybe(frame));
            }
            FlowWaitUpdate(flow);
        }
    }
    return off;
}
