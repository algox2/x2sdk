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
// Source: cpp/lib_snf/pcap.cpp
//

#include "include/algo.h"
#include "include/lib_snf.h"


// -----------------------------------------------------------------------------

// Return the record at the head of VANTAGE's capture bytes when all of it has arrived, or
// NULL when the next record is incomplete or the file header has not been read.
ietf::Pcaprec *lib_snf::PcapHead(lib_snf::FVantage &vantage) {
    algo::memptr rest = algo::RestFrom(ary_Getary(vantage.pcap), vantage.pcap_off);
    ietf::Pcaprec *rec = (ietf::Pcaprec*)rest.elems;
    bool whole = vantage.pcap_hdr
        && elems_N(rest) >= ssizeof(ietf::Pcaprec)
        && elems_N(rest) >= ssizeof(ietf::Pcaprec) + i64(rec->caplen);
    return whole ? rec : NULL;
}

// Return the capture time of the record REC of VANTAGE, in nanoseconds since the epoch.
// The file header says whether the record counts the fraction of its second in
// microseconds or nanoseconds.
u64 lib_snf::PcapTs(lib_snf::FVantage &vantage, ietf::Pcaprec &rec) {
    u64 frac = vantage.pcap_nsec ? u64(rec.ts_usec) : u64(rec.ts_usec) * 1000;
    return u64(rec.ts_sec) * 1000000000 + frac;
}

// Throw when the record header at the head of VANTAGE's capture bytes names a frame longer
// than any capture holds.  Such a header means the bytes are not a capture, and a reader
// waiting for the rest of the record would hold every byte that follows.
static void RecCheck(lib_snf::FVantage &vantage) {
    algo::memptr rest = algo::RestFrom(ary_Getary(vantage.pcap), vantage.pcap_off);
    ietf::Pcaprec *rec = (ietf::Pcaprec*)rest.elems;
    u32 caplen = vantage.pcap_hdr && elems_N(rest) >= ssizeof(ietf::Pcaprec) ? rec->caplen : 0;
    vrfy(caplen <= 262144, tempstr() << "lib_snf.pcap_bad"
         << Keyval("caplen", caplen)
         << Keyval("comment", "a record longer than any frame"));
}

// Append BYTES, the next bytes of VANTAGE's capture file, to what VANTAGE holds.  The
// first 24 bytes of the file are its header, which says how each frame's link header looks
// and how each record counts time; it is read once enough of it has arrived.  Bytes arrive
// in pieces cut wherever the sender cut them, so a record can span any number of appends.
// The bytes already taken are dropped from the front once they are at least half of what
// is held, which keeps each byte's cost constant.  A header naming no pcap format, or a
// record longer than any frame a capture holds, means the bytes are not a capture, and
// the call throws.
void lib_snf::PcapAppend(lib_snf::FVantage &vantage, algo::memptr bytes) {
    if (vantage.pcap_off > 0 && vantage.pcap_off * 2 >= ary_N(vantage.pcap)) {
        ary_RemRegion(vantage.pcap, 0, vantage.pcap_off);
        vantage.pcap_off = 0;
    }
    ary_Addary(vantage.pcap, bytes);
    if (!vantage.pcap_hdr && ary_N(vantage.pcap) >= ssizeof(ietf::Pcaphdr)) {
        ietf::Pcaphdr &hdr = *(ietf::Pcaphdr*)vantage.pcap.ary_elems;
        bool usec = hdr.magic == 0xa1b2c3d4;
        bool nsec = hdr.magic == 0xa1b23c4d;
        vrfy(usec || nsec, tempstr() << "lib_snf.pcap_bad"
             << Keyval("magic", hdr.magic)
             << Keyval("comment", "not a pcap capture"));
        vantage.linktype = hdr.linktype;
        vantage.pcap_nsec = nsec;
        vantage.pcap_hdr = true;
        vantage.pcap_off = ssizeof(ietf::Pcaphdr);
    }
    RecCheck(vantage);
}

// Take the record at the head of VANTAGE's capture bytes as a frame captured there, and
// move past it.  Call it only while PcapHead returns a record.
void lib_snf::PcapTake(lib_snf::FVantage &vantage) {
    ietf::Pcaprec &rec = *lib_snf::PcapHead(vantage);
    u64 ts_ns = lib_snf::PcapTs(vantage, rec);
    u32 caplen = rec.caplen;
    vantage.pcap_off += ssizeof(ietf::Pcaprec) + i64(caplen);
    lib_snf::FrameIn(vantage, (u8*)(&rec + 1), caplen, ts_ns);
    RecCheck(vantage);
}

// -----------------------------------------------------------------------------

// Append the file header of a capture to OUT: microsecond record times and ethernet link
// headers, the format every pcap reader accepts.
void lib_snf::PcapHdrWrite(algo::cstring &out) {
    ietf::Pcaphdr hdr;
    out << algo::strptr((char*)&hdr, sizeof(hdr));
}

// Append to OUT one capture record holding a tcp segment from SRC to DST, captured at
// TS_NS: an ethernet header naming IPv4, an IPv4 header naming tcp, and a tcp header with
// no options carrying tcp seq SEQ, the flags SYN says, and PAYLOAD.  A segment that is not
// a SYN carries an ack.  The record keeps the time to the microsecond.
void lib_snf::PcapSegmentWrite(algo::cstring &out, ietf::Ipport src, ietf::Ipport dst, u32 seq, bool syn, algo::strptr payload, u64 ts_ns) {
    ietf::Ethhdr eth;
    ethertype_Set(eth, ietf_Ethhdr_ethertype_ipv4);
    ietf::Iphdr ip;
    memset(&ip, 0, sizeof(ip));
    version_Set(ip, 4);
    ihl_Set(ip, 5);
    tot_len_Set(ip, u16(sizeof(ietf::Iphdr) + sizeof(ietf::Tcphdr) + payload.n_elems));
    ip.ttl = 64;
    ip.protocol = ietf_Iphdr_protocol_tcp;
    saddr_Set(ip, src.ip.ipv4);
    daddr_Set(ip, dst.ip.ipv4);
    ietf::Tcphdr tcp;
    memset(&tcp, 0, sizeof(tcp));
    source_Set(tcp, src.port);
    dest_Set(tcp, dst.port);
    seq_Set(tcp, seq);
    doff_Set(tcp, 5);
    syn_Set(tcp, syn);
    ack_Set(tcp, !syn);
    window_Set(tcp, 65535);
    u32 len = u32(sizeof(eth) + sizeof(ip) + sizeof(tcp) + payload.n_elems);
    ietf::Pcaprec rec;
    rec.ts_sec = u32(ts_ns / 1000000000);
    rec.ts_usec = u32((ts_ns % 1000000000) / 1000);
    rec.caplen = len;
    rec.len = len;
    out << algo::strptr((char*)&rec, sizeof(rec));
    out << algo::strptr((char*)&eth, sizeof(eth));
    out << algo::strptr((char*)&ip, sizeof(ip));
    out << algo::strptr((char*)&tcp, sizeof(tcp));
    out << payload;
}
