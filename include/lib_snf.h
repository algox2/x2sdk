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
// Header: include/lib_snf.h
//

#include "include/gen/lib_snf_gen.h"
#include "include/gen/lib_snf_gen.inl.h"

namespace lib_snf { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_snf/lib_snf.cpp
    //

    // Put FLOW on its vantage's two heaps of waiting flows, or take it off them.  The gap
    // heap holds a flow while it holds frames past a gap, at the oldest one's capture time,
    // and decides when the gap is skipped.  The pending heap holds a flow while it may still
    // hand over a message captured in the past, at the oldest such capture time: its held
    // frames, and the bytes of a flow that has not confirmed its place, since confirming hands
    // over the messages it holds, each at its own frame's time.  A confirmed flow's buffer
    // holds only a partial message, which takes the time of a frame not yet taken.
    void FlowWaitUpdate(lib_snf::FFlow &flow);

    // Return the oldest capture time a message VANTAGE may still hand over can take, or the
    // largest time when it holds none.  No message handed over later was captured before it,
    // so a reader that ages requests across several vantages ages them no further than this.
    u64 HeldTs(lib_snf::FVantage &vantage);

    // Skip every gap a flow of VANTAGE is waiting on and take what follows, as the end of a
    // capture does: no frame is still coming.
    void FlowDrainAll(lib_snf::FVantage &vantage);

    // Set whether the flows of FRAMING are decoded to ARMED, and forget the framing's
    // connections.  The frames between two armed spans went undecoded, so a connection held
    // across them would resume in the middle of its bytes.  It comes back on its next frame
    // and confirms its place.
    void FramingArm(lib_snf::FFraming &framing, bool armed);

    // Take the frame of LEN bytes at PKT, captured at VANTAGE at TS_NS, and take its tcp
    // segment.  TS_HW says the NIC stamped TS_NS; a capture that cannot tell, a pcap replay,
    // leaves it false.  The frame moves VANTAGE's clock forward, the gaps that clock has
    // waited out are skipped, and the connections quiet for a minute are forgotten.  The link
    // header is VANTAGE's: ethernet, or linux cooked capture v2 for `tcpdump -i any`.  A frame
    // that is not IPv4 tcp is not decoded.  A frame whose headers do not fit in it, or name
    // lengths it cannot hold, counts as a decode error.
    void FrameIn(lib_snf::FVantage &vantage, u8 *pkt, u32 len, u64 ts_ns, bool ts_hw = false);

    // -------------------------------------------------------------------
    // cpp/lib_snf/pcap.cpp
    //

    // Return the record at the head of VANTAGE's capture bytes when all of it has arrived, or
    // NULL when the next record is incomplete or the file header has not been read.
    ietf::Pcaprec *PcapHead(lib_snf::FVantage &vantage);

    // Return the capture time of the record REC of VANTAGE, in nanoseconds since the epoch.
    // The file header says whether the record counts the fraction of its second in
    // microseconds or nanoseconds.
    u64 PcapTs(lib_snf::FVantage &vantage, ietf::Pcaprec &rec);

    // Append BYTES, the next bytes of VANTAGE's capture file, to what VANTAGE holds.  The
    // first 24 bytes of the file are its header, which says how each frame's link header looks
    // and how each record counts time; it is read once enough of it has arrived.  Bytes arrive
    // in pieces cut wherever the sender cut them, so a record can span any number of appends.
    // The bytes already taken are dropped from the front once they are at least half of what
    // is held, which keeps each byte's cost constant.  A header naming no pcap format, or a
    // record longer than any frame a capture holds, means the bytes are not a capture, and
    // the call throws.
    void PcapAppend(lib_snf::FVantage &vantage, algo::memptr bytes);

    // Take the record at the head of VANTAGE's capture bytes as a frame captured there, and
    // move past it.  Call it only while PcapHead returns a record.
    void PcapTake(lib_snf::FVantage &vantage);

    // Append the file header of a capture to OUT: microsecond record times and ethernet link
    // headers, the format every pcap reader accepts.
    void PcapHdrWrite(algo::cstring &out);

    // Append to OUT one capture record holding a tcp segment from SRC to DST, captured at
    // TS_NS: an ethernet header naming IPv4, an IPv4 header naming tcp, and a tcp header with
    // no options carrying tcp seq SEQ, the flags SYN says, and PAYLOAD.  A segment that is not
    // a SYN carries an ack.  The record keeps the time to the microsecond.
    void PcapSegmentWrite(algo::cstring &out, ietf::Ipport src, ietf::Ipport dst, u32 seq, bool syn, algo::strptr payload, u64 ts_ns);

    // -------------------------------------------------------------------
    // cpp/lib_snf/req.cpp
    //

    // Open the request KEY, first seen at TS_NS, with no sighting recorded, and return it; or
    // return NULL when maxreq requests are already held.  TS_HW says the NIC stamped TS_NS,
    // which decides with the other side's stamp how the request's latency is graded.  The cap
    // refuses and does not retire the oldest to make room, because an app may hold several
    // requests through one dispatch: a kafka produce response holds its produce, the oldest in
    // the table, while it opens a fetch request per record.
    lib_snf::FReq *ReqNew(lib_snf::Reqkey &key, u64 ts_ns, bool ts_hw = false);

    // Record that REQ had its sighting ISIGHT, a number below 4 that the app assigns, at
    // TS_NS.  A second sighting of one number keeps the first one's time.
    void ReqSee(lib_snf::FReq &req, int isight, u64 ts_ns);

    // Expire every request first seen more than WAIT_NS before CLOCK, oldest first, handing
    // each to h_req_expire and then deleting it.  The hook may read the request and write what
    // it knows, and leaves the deleting to this call.
    void ReqRetire(u64 clock, u64 wait_ns);

    // -------------------------------------------------------------------
    // cpp/lib_snf/snap.cpp
    //

    // Append to OUT the state lib_snf holds for VANTAGE, as a blob SnapRead takes.
    void SnapWrite(lib_snf::FVantage &vantage, algo::ByteAry &out);

    // Build in VANTAGE, which holds nothing yet, the state BLOB describes, as SnapWrite wrote
    // it.  Each connection is decoded as the framing its server port names now, so the app
    // sets up its framings and server ports before it restores.  The blob opens with the
    // version of its layout, and a blob of another version throws.  Return the bytes of BLOB
    // the vantage took.
    i64 SnapRead(lib_snf::FVantage &vantage, algo::memptr blob);
}
