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
// Source: cpp/lib_snf/lib_snf.cpp
//
// A vantage is one capture point: an interface a sniffer reads, or one host's pcap
// capture.  Every frame captured there arrives at FrameIn with its vantage.  A tcp segment
// toward or from a server port of an armed framing becomes an FFrame on its flow's heap,
// ordered by tcp seq.  FlowDrain takes frames off the heap while they are contiguous with
// what the flow holds and parses every whole message after each one.  The app receives
// each message through h_msg, with the capture time of the frame that completed it.
// Connections and the clock that ages them belong to a vantage: two hosts capturing one
// connection see the same endpoints with disagreeing clocks, so a process reading both
// keeps two connections and judges each one's waits by its own capture's time.  A framing
// whose messages open with an ams header has its length judged here; any other framing's
// length comes from the app through h_msglen.

#include "include/algo.h"
#include "include/lib_snf.h"

// -----------------------------------------------------------------------------

// Return the length of the ams message BUF opens with: positive for a header of a type the
// wire protocol defines and a length from a header's own size up to MAXFRAME, 0 when BUF
// holds less than a header, -1 otherwise.  The MAXFRAME bound keeps noise that names a
// gigabyte from holding a flow that waits for bytes that never come.
static i64 AmsMsgLength(u32 maxframe, algo::memptr buf) {
    i64 ret = 0;
    if (elems_N(buf) >= ssizeof(ams::MsgHeader)) {
        ams::MsgHeader *hdr = (ams::MsgHeader*)buf.elems;
        bool valid = ams::type_ToCstr(*hdr) != NULL
            && hdr->length >= sizeof(ams::MsgHeader)
            && hdr->length <= maxframe;
        ret = valid ? i64(hdr->length) : -1;
    }
    return ret;
}

// Return the length of the message BUF opens with on FLOW, valid by FLOW's framing: a
// positive length for a valid header, 0 when BUF holds too few bytes to judge, -1 when it
// opens with no message.  The length may exceed what BUF holds.  A framing that is not ams
// asks the app, and an app that installed no length rule decodes nothing of it.
static i64 MsgLength(lib_snf::FFlow &flow, algo::memptr buf) {
    lib_snf::FFraming &framing = *flow.p_conn->p_framing;
    lib_snf::Msgcheck check;
    check.p_flow = &flow;
    check.buf = buf;
    check.len = -1;
    if (framing.ams) {
        check.len = AmsMsgLength(framing.maxframe, buf);
    } else {
        lib_snf::h_msglen_Call(check);
    }
    return check.len;
}

// Hand the whole message MSG of FLOW to the app, with the capture time of the frame that
// completed it in MARK.  The message goes through the hook h_msg while FLOW still holds
// its bytes: the next frame may make the flow lose its place and drop them, so a message
// queued for a later step could be gone by the time the step ran.
static void MsgDispatch(lib_snf::FFlow &flow, algo::memptr msg, lib_snf::Mark &mark) {
    lib_snf::_db.cur_msg = msg;
    lib_snf::_db.cur_ts_ns = mark.ts_ns;
    lib_snf::_db.cur_ts_hw = mark.ts_hw;
    lib_snf::h_msg_Call(flow);
}

// Return 1 when BUF opens with three whole valid messages of FLOW's protocol in a row, 0
// when what BUF holds is valid so far and too short to tell, and -1 when one of the first
// three messages is invalid.  A flow that lost its place cannot tell a message boundary
// from the middle of a message, where a few payload bytes can read as a header of a known
// type and plausible length.  Three valid messages running back to back from one offset do
// not happen by chance.
static int ChainCheck(lib_snf::FFlow &flow, algo::memptr buf) {
    int ret = 0;
    i64 off = 0;
    int nmsg = 0;
    bool more = true;
    while (more) {
        i64 len = MsgLength(flow, algo::RestFrom(buf, off));
        if (len < 0) {
            ret = -1;
            more = false;
        } else if (len == 0 || off + len > elems_N(buf)) {
            more = false;
        } else {
            off += len;
            nmsg++;
            ret = nmsg == 3 ? 1 : 0;
            more = nmsg < 3;
        }
    }
    return ret;
}

// Return the mark of the frame of FLOW that holds the byte before unwrapped tcp seq END,
// which says when a message ending at END was complete and whether the NIC stamped that
// time.  IMARK is where the search starts and is left on the frame found; the messages of
// one parse end at increasing seqs, so carrying IMARK visits each mark once.  Past the
// last mark the message takes the vantage's newest capture time, a software one.
static lib_snf::Mark FrameMarkAt(lib_snf::FFlow &flow, i64 &imark, u64 end) {
    while (imark < lib_snf::mark_N(flow) && lib_snf::mark_qFind(flow, u64(imark)).end < end) {
        imark++;
    }
    lib_snf::Mark ret;
    if (imark < lib_snf::mark_N(flow)) {
        ret = lib_snf::mark_qFind(flow, u64(imark));
    } else {
        ret.end = end;
        ret.ts_ns = flow.p_vantage->ts_frame;
    }
    return ret;
}

// Parse every whole message FLOW's buffer holds, dispatch each, and drop the bytes
// parsed.  A confirmed flow takes one message after another; an invalid one means the
// flow has lost its place and it stops trusting what follows.  An unconfirmed flow drops
// one byte at a time until three valid messages run from its position, then takes them as
// a confirmed flow does.  Each message takes the capture time of the frame that completed
// it.
//
// A message may span thousands of frames and the flow parses after each, so a parse that
// completes nothing costs nothing per frame held: the frame times are searched from where
// the last message ended, and the marks dropped are the prefix the parsed bytes cover.
static void FlowParse(lib_snf::FFlow &flow) {
    algo::memptr buf = buf_Getary(flow);
    u64 buf_seq = flow.next_seq - u64(elems_N(buf));
    i64 off = 0;
    i64 imark = 0;
    bool more = true;
    while (more) {
        algo::memptr rest = algo::RestFrom(buf, off);
        i64 len = flow.nvalid >= 3 ? MsgLength(flow, rest) : 0;
        int chain = flow.nvalid < 3 ? ChainCheck(flow, rest) : 0;
        if (flow.nvalid < 3 && chain > 0) {
            flow.nvalid = 3;
            lib_snf::_db.trace.n_flow_confirm++;
        } else if (flow.nvalid < 3 && chain < 0) {
            off++;
        } else if (flow.nvalid < 3) {
            more = false;
        } else if (len < 0) {
            flow.nvalid = 0;
            lib_snf::_db.trace.n_msg_bad++;
        } else if (len == 0 || len > elems_N(rest)) {
            more = false;
        } else {
            lib_snf::Mark mark = FrameMarkAt(flow, imark, buf_seq + u64(off + len));
            MsgDispatch(flow, algo::FirstN(rest, len), mark);
            off += len;
        }
    }
    buf_RemRegion(flow, 0, off);
    u64 keep = flow.next_seq - u64(buf_N(flow));
    i64 ndone = 0;
    while (ndone < mark_N(flow) && mark_qFind(flow, u64(ndone)).end <= keep) {
        ndone++;
    }
    mark_RemRegion(flow, 0, ndone);
}

// Forget every byte FLOW holds and where its messages begin, and resume taking bytes at
// unwrapped tcp seq SEQ.  The flow then has to confirm its place again.
static void FlowLose(lib_snf::FFlow &flow, u64 seq) {
    buf_RemoveAll(flow);
    mark_RemoveAll(flow);
    flow.nvalid = 0;
    flow.next_seq = seq;
}

// Append the bytes of FRAME past what FLOW holds to FLOW's buffer, and mark where they end
// and when they were captured.
static void FlowTake(lib_snf::FFlow &flow, lib_snf::FFrame &frame) {
    u64 end = frame.seq + u64(payload_N(frame));
    buf_Addary(flow, algo::RestFrom(payload_Getary(frame), i64(flow.next_seq - frame.seq)));
    lib_snf::Mark &mark = mark_Alloc(flow);
    mark.end = end;
    mark.ts_ns = frame.ts_ns;
    mark.ts_hw = frame.ts_hw;
    flow.next_seq = end;
}

// Take FLOW's held frames in seq order while they are contiguous with what it holds,
// parsing after each, and leave the flow on its vantage's gap heap while frames wait past
// a gap.  FORCE skips every gap at once, as the end of a capture does.
//
// A frame wholly before the flow's position is a retransmission and is dropped.  A frame
// past a gap waits for the missing segment to arrive out of order.  Once the oldest frame
// the flow holds has waited gap_wait_ns, 10ms, of its vantage's capture time, or the flow
// holds more than a thousand frames, the flow skips the gap, loses its place, and confirms
// it again from the frames that follow.
static void FlowDrain(lib_snf::FFlow &flow, bool force) {
    u64 ts_frame = flow.p_vantage->ts_frame;
    bool more = true;
    while (more) {
        lib_snf::FFrame *frame = lib_snf::bh_frame_First(flow);
        lib_snf::FFrame *oldest = lib_snf::zd_frame_First(flow);
        u64 end = frame ? frame->seq + u64(payload_N(*frame)) : 0;
        bool stale = frame && (force
                               || ts_frame >= oldest->ts_ns + lib_snf::_db.gap_wait_ns
                               || lib_snf::bh_frame_N(flow) > 1000);
        if (!frame) {
            more = false;
        } else if (end <= flow.next_seq) {
            lib_snf::_db.trace.n_tcp_dup++;
            lib_snf::frame_Delete(*frame);
        } else if (frame->seq <= flow.next_seq) {
            FlowTake(flow, *frame);
            lib_snf::frame_Delete(*frame);
            FlowParse(flow);
        } else if (stale) {
            lib_snf::_db.trace.n_tcp_gap++;
            FlowLose(flow, frame->seq);
        } else {
            more = false;
        }
    }
    lib_snf::FlowWaitUpdate(flow);
}

// Put FLOW on its vantage's two heaps of waiting flows, or take it off them.  The gap
// heap holds a flow while it holds frames past a gap, at the oldest one's capture time,
// and decides when the gap is skipped.  The pending heap holds a flow while it may still
// hand over a message captured in the past, at the oldest such capture time: its held
// frames, and the bytes of a flow that has not confirmed its place, since confirming hands
// over the messages it holds, each at its own frame's time.  A confirmed flow's buffer
// holds only a partial message, which takes the time of a frame not yet taken.
void lib_snf::FlowWaitUpdate(lib_snf::FFlow &flow) {
    lib_snf::FVantage &vantage = *flow.p_vantage;
    lib_snf::FFrame *oldest = zd_frame_First(flow);
    u64 ts_held = oldest ? oldest->ts_ns : UINT64_MAX;
    u64 ts_buf = flow.nvalid < 3 && mark_N(flow) > 0 ? mark_qFind(flow, 0).ts_ns : UINT64_MAX;
    u64 ts_pend = u64_Min(ts_held, ts_buf);
    bh_flow_gap_Remove(vantage, flow);
    bh_flow_pend_Remove(vantage, flow);
    if (oldest) {
        flow.gap_key.ts = ts_held;
        flow.gap_key.flow = flow.flow;
        bh_flow_gap_Insert(vantage, flow);
    }
    if (ts_pend != UINT64_MAX) {
        flow.pend_key.ts = ts_pend;
        flow.pend_key.flow = flow.flow;
        bh_flow_pend_Insert(vantage, flow);
    }
}

// Return the oldest capture time a message VANTAGE may still hand over can take, or the
// largest time when it holds none.  No message handed over later was captured before it,
// so a reader that ages requests across several vantages ages them no further than this.
u64 lib_snf::HeldTs(lib_snf::FVantage &vantage) {
    lib_snf::FFlow *flow = bh_flow_pend_First(vantage);
    return flow ? flow->pend_key.ts : UINT64_MAX;
}

// Skip every gap VANTAGE's clock has waited out, and take what follows each.  A gap is
// waited out once the oldest frame its flow holds has waited gap_wait_ns of the vantage's
// capture time, which moves only with a frame.  The frame that moves the clock is the
// moment to skip, so a reader that merges several captures sees each skip at the same
// frame in every run.
static void GapDrain(lib_snf::FVantage &vantage) {
    bool more = true;
    while (more) {
        lib_snf::FFlow *flow = lib_snf::bh_flow_gap_First(vantage);
        more = flow && vantage.ts_frame >= flow->gap_key.ts + lib_snf::_db.gap_wait_ns;
        if (more) {
            FlowDrain(*flow, false);
        }
    }
}

// Skip every gap a flow of VANTAGE is waiting on and take what follows, as the end of a
// capture does: no frame is still coming.
void lib_snf::FlowDrainAll(lib_snf::FVantage &vantage) {
    while (lib_snf::FFlow *flow = bh_flow_gap_First(vantage)) {
        FlowDrain(*flow, true);
    }
}

// Set whether the flows of FRAMING are decoded to ARMED, and forget the framing's
// connections.  The frames between two armed spans went undecoded, so a connection held
// across them would resume in the middle of its bytes.  It comes back on its next frame
// and confirms its place.
void lib_snf::FramingArm(lib_snf::FFraming &framing, bool armed) {
    framing.armed = armed;
    while (lib_snf::FConn *conn = zd_conn_First(framing)) {
        conn_Delete(*conn);
    }
}

// -----------------------------------------------------------------------------

// Return the flow from SRC to DST seen at VANTAGE, creating it and its connection on
// first sight.  REQUEST says the flow runs toward the server port, FRAMING is the protocol
// of that port, SEQ is the tcp seq of the frame at hand, from which a new flow takes its
// position, and TS_NS is the frame's capture time, which makes the connection the most
// recently heard at its vantage.
static lib_snf::FFlow &FlowGet(lib_snf::FVantage &vantage, ietf::Ipport src, ietf::Ipport dst, bool request, lib_snf::FFraming &framing, u32 seq, u64 ts_ns) {
    lib_snf::Flow key;
    key.src = src;
    key.dst = dst;
    lib_snf::Flow connkey;
    connkey.src = src < dst ? src : dst;
    connkey.dst = src < dst ? dst : src;
    lib_snf::FConn *conn = lib_snf::ind_conn_Find(vantage, connkey);
    lib_snf::FFlow *flow = NULL;
    // A tuple is any peer's choice, so a new one past maxconn makes room by forgetting the
    // quietest connection, which comes back unconfirmed if it speaks again.
    lib_snf::FConn *quietest = !conn && lib_snf::_db.maxconn > 0 && lib_snf::ind_conn_N(vantage) >= i32(lib_snf::_db.maxconn) ? lib_snf::zd_conn_First(vantage) : NULL;
    if (quietest) {
        lib_snf::_db.trace.n_conn_evict++;
        lib_snf::conn_Delete(*quietest);
    }
    if (!conn) {
        conn = &lib_snf::conn_Alloc();
        conn->conn = connkey;
        conn->p_framing = &framing;
        conn->p_vantage = &vantage;
        vrfy_(lib_snf::conn_XrefMaybe(*conn));
    }
    ind_beg(lib_snf::conn_zd_flow_curs, conn_flow, *conn) {
        if (conn_flow.flow == key) {
            flow = &conn_flow;
        }
    }ind_end;
    if (!flow) {
        flow = &lib_snf::flow_Alloc();
        flow->flow = key;
        flow->p_conn = conn;
        flow->p_vantage = &vantage;
        flow->request = request;
        flow->next_seq = (u64(1) << 32) | seq;
        vrfy_(lib_snf::flow_XrefMaybe(*flow));
    }
    conn->ts_ns = ts_ns;
    lib_snf::zd_conn_Remove(vantage, *conn);
    lib_snf::zd_conn_Insert(vantage, *conn);
    return *flow;
}

// Take the tcp segment from SRC to DST seen at VANTAGE, with header TCP and payload
// PAYLOAD, captured at TS_NS, onto its flow, and take what can be taken.  TS_HW says the
// NIC stamped TS_NS.  A segment whose ports name no server port of an armed framing is
// traffic the app does not decode.  The 32-bit tcp seq is unwrapped against the flow's
// position.  A SYN says where the flow's bytes begin, so the flow is confirmed from its
// first byte.
static void SegmentIn(lib_snf::FVantage &vantage, ietf::Ipport src, ietf::Ipport dst, ietf::Tcphdr &tcp, algo::memptr payload, u64 ts_ns, bool ts_hw) {
    lib_snf::FSrvport *srv_dst = lib_snf::ind_srvport_Find(dst.port);
    lib_snf::FSrvport *srvport = srv_dst ? srv_dst : lib_snf::ind_srvport_Find(src.port);
    lib_snf::FFraming *framing = srvport ? srvport->p_framing : NULL;
    if (rst_Get(tcp)) {
        lib_snf::_db.trace.n_tcp_reset++;
    }
    if (framing && framing->armed) {
        u32 seq32 = seq_Get(tcp);
        lib_snf::FFlow &flow = FlowGet(vantage, src, dst, srv_dst != NULL, *framing, seq32, ts_ns);
        u64 seq = u64(i64(flow.next_seq) + i64(i32(seq32 - u32(flow.next_seq))));
        if (syn_Get(tcp)) {
            FlowLose(flow, seq + 1);
            flow.nvalid = 3;
            lib_snf::FlowWaitUpdate(flow);
        }
        if (elems_N(payload) > 0) {
            lib_snf::FFrame &frame = lib_snf::frame_Alloc();
            frame.p_flow = &flow;
            frame.seq = seq;
            frame.ts_ns = ts_ns;
            frame.ts_hw = ts_hw;
            payload_Addary(frame, payload);
            vrfy_(lib_snf::frame_XrefMaybe(frame));
            FlowDrain(flow, false);
        }
    }
}

// Forget every connection of VANTAGE that has carried no frame for a minute of its
// capture time.  Each reconnect and ephemeral port is a new connection, so a sniffer that
// stays up for weeks would hold one for every connection it ever saw.  A connection that
// was only quiet comes back on its next frame, unconfirmed.  The minute also bounds how
// long a flow that never confirms its place holds back HeldTs.
static void ConnRetire(lib_snf::FVantage &vantage) {
    bool more = true;
    while (more) {
        lib_snf::FConn *conn = lib_snf::zd_conn_First(vantage);
        more = conn && vantage.ts_frame > conn->ts_ns + u64(60) * 1000000000;
        if (more) {
            lib_snf::_db.trace.n_conn_expire++;
            lib_snf::conn_Delete(*conn);
        }
    }
}

// Take the frame of LEN bytes at PKT, captured at VANTAGE at TS_NS, and take its tcp
// segment.  TS_HW says the NIC stamped TS_NS; a capture that cannot tell, a pcap replay,
// leaves it false.  The frame moves VANTAGE's clock forward, the gaps that clock has
// waited out are skipped, and the connections quiet for a minute are forgotten.  The link
// header is VANTAGE's: ethernet, or linux cooked capture v2 for `tcpdump -i any`.  A frame
// that is not IPv4 tcp is not decoded.  A frame whose headers do not fit in it, or name
// lengths it cannot hold, counts as a decode error.
void lib_snf::FrameIn(lib_snf::FVantage &vantage, u8 *pkt, u32 len, u64 ts_ns, bool ts_hw DFLTVAL(false)) {
    vantage.nframe++;
    vantage.ts_frame = u64_Max(vantage.ts_frame, ts_ns);
    bool sll2 = vantage.linktype == ietf_Pcaphdr_linktype_linux_sll2;
    u32 link_len = sll2 ? 20 : u32(sizeof(ietf::Ethhdr));
    u32 ethertype_off = sll2 ? 0 : u32(sizeof(ietf::Ethhdr)) - 2;
    u16 ethertype = len >= link_len ? u16((pkt[ethertype_off] << 8) | pkt[ethertype_off + 1]) : 0;
    ietf::Iphdr *ip = (ietf::Iphdr*)(pkt + link_len);
    bool ip_fits = len >= link_len + u32(sizeof(ietf::Iphdr));
    u32 ip_hdr_len = ip_fits ? u32(ihl_Get(*ip)) * 4 : 0;
    bool tcp_fits = ip_fits && ip_hdr_len >= sizeof(ietf::Iphdr) && len >= link_len + ip_hdr_len + u32(sizeof(ietf::Tcphdr));
    ietf::Tcphdr *tcp = (ietf::Tcphdr*)(pkt + link_len + ip_hdr_len);
    u32 tcp_hdr_len = tcp_fits ? u32(doff_Get(*tcp)) * 4 : 0;
    u32 tot_len = ip_fits ? tot_len_Get(*ip) : 0;
    if (ethertype != ietf_Ethhdr_ethertype_ipv4) {
        // nothing to decode
    } else if (!ip_fits) {
        _db.trace.n_tcp_decode_err++;
    } else if (ip->protocol != ietf_Iphdr_protocol_tcp) {
        // nothing to decode
    } else if (!tcp_fits
               || tcp_hdr_len < sizeof(ietf::Tcphdr)
               || tot_len < ip_hdr_len + tcp_hdr_len
               || link_len + tot_len > len) {
        _db.trace.n_tcp_decode_err++;
    } else {
        ietf::Ipport src(ietf::Ipv4(saddr_Get(*ip)), source_Get(*tcp));
        ietf::Ipport dst(ietf::Ipv4(daddr_Get(*ip)), dest_Get(*tcp));
        algo::memptr payload((u8*)tcp + tcp_hdr_len, tot_len - ip_hdr_len - tcp_hdr_len);
        SegmentIn(vantage, src, dst, *tcp, payload, ts_ns, ts_hw);
    }
    GapDrain(vantage);
    ConnRetire(vantage);
}
