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
// Target: lib_x2prot (lib) -- Library containing all X2 protocols
// Exceptions: yes
// Source: cpp/lib_x2prot/txnmsg.cpp -- The record's coordinates and the messages it carries
//

#include "include/algo.h"
#include "include/lib_x2prot.h"


// Fill CONTAINER/SEQ (room for n_stream_axis) with the distinct (stream, position)
// pairs TXNMSG occupies and return the count.  The primary stream, the log for a
// sealed record or the lane for an unsealed lane message, comes first.  An axis is
// listed when its position is assigned (SeqPresentQ) and its stream is not already
// listed, since a coordinate with an absent axis projects onto a coarser stream.
// Each position is the first of the TxnmsgSpan positions the record occupies on
// that axis.
int lib_x2prot::StreamAxes(x2::Txnmsg &txnmsg, x2::StreamId *stream_id, algo::SeqType *seq) {
    bool sealed = x2::SeqPresentQ(txnmsg.part_seq);
    x2::StreamId cand_stream[lib_x2prot::n_stream_axis];
    algo::SeqType cand_seq[lib_x2prot::n_stream_axis];
    cand_stream[0] = sealed ? x2::LogOf(txnmsg.stream_id) : x2::LaneOf(txnmsg.stream_id);
    cand_seq[0]       = sealed ? txnmsg.part_seq : txnmsg.lane_seq;
    cand_stream[1] = x2::StreamOf(txnmsg.stream_id);
    cand_seq[1]       = txnmsg.stream_seq;
    cand_stream[2] = x2::LaneOf(txnmsg.stream_id);
    cand_seq[2]       = txnmsg.lane_seq;
    int n = 0;
    for (int i = 0; i < lib_x2prot::n_stream_axis; i++) {
        bool dup = false;
        for (int j = 0; j < n; j++) {
            dup = dup || stream_id[j] == cand_stream[i];
        }
        if (!dup && x2::SeqPresentQ(cand_seq[i])) {
            stream_id[n] = cand_stream[i];
            seq[n] = cand_seq[i];
            n++;
        }
    }
    return n;
}

// Return TXNMSG's first position on STREAM_ID, or SeqNone when the record does not
// occupy it; an unsealed lane message occupies only its lane.  The record occupies
// TxnmsgSpan positions from the one returned.  The answer is the one StreamAxes
// lists for STREAM_ID: the first of the primary, stream and lane axes, in that
// order, whose stream is STREAM_ID and whose position is assigned.
algo::SeqType lib_x2prot::StreamSeq(x2::Txnmsg &txnmsg, x2::StreamId stream_id) {
    bool sealed = x2::SeqPresentQ(txnmsg.part_seq);
    x2::StreamId primary = sealed ? x2::LogOf(txnmsg.stream_id) : x2::LaneOf(txnmsg.stream_id);
    algo::SeqType primary_seq = sealed ? txnmsg.part_seq : txnmsg.lane_seq;
    algo::SeqType ret = x2::SeqNone();
    if (stream_id == primary && x2::SeqPresentQ(primary_seq)) {
        ret = primary_seq;
    } else if (stream_id == x2::StreamOf(txnmsg.stream_id) && x2::SeqPresentQ(txnmsg.stream_seq)) {
        ret = txnmsg.stream_seq;
    } else if (stream_id == x2::LaneOf(txnmsg.stream_id) && x2::SeqPresentQ(txnmsg.lane_seq)) {
        ret = txnmsg.lane_seq;
    }
    return ret;
}

// TRUE when TXNMSG occupies position SEQ on STREAM_ID: the record's first position
// there is at or below SEQ and its span reaches past it.
bool lib_x2prot::TxnmsgCoversQ(x2::Txnmsg &txnmsg, x2::StreamId stream_id, algo::SeqType seq) {
    algo::SeqType first = StreamSeq(txnmsg, stream_id);
    return x2::SeqPresentQ(first) && seq.value >= first.value && seq.value < first.value + TxnmsgSpan(txnmsg);
}

// The message at index IDX of TXNMSG's payload, counted from zero, or NULL when
// the record carries fewer messages.
ams::MsgHeader *lib_x2prot::TxnmsgMsg(x2::Txnmsg &txnmsg, u32 idx) {
    ams::MsgHeader *ret = NULL;
    u32 i = 0;
    ind_beg(x2::Txnmsg_payload_curs, msg, txnmsg) {
        if (!ret && i == idx) {
            ret = &msg;
        }
        i++;
    }ind_end;
    return ret;
}

// Advance every present position of TXNMSG by N.
static void SeqShift(x2::Txnmsg &txnmsg, u32 n) {
    if (x2::SeqPresentQ(txnmsg.part_seq)) {
        txnmsg.part_seq.value += n;
    }
    if (x2::SeqPresentQ(txnmsg.stream_seq)) {
        txnmsg.stream_seq.value += n;
    }
    if (x2::SeqPresentQ(txnmsg.lane_seq)) {
        txnmsg.lane_seq.value += n;
    }
}

// Write into BUF a record carrying TXNMSG's messages [BEG, END) and return it:
// TXNMSG's header with every present position advanced by BEG and nmsg set to
// END-BEG, then those messages back to back.  A batch is served this way to a
// reader whose range begins or ends inside it.  BEG at or past END, or END past
// the record's span, yields NULL and leaves BUF empty.
x2::Txnmsg *lib_x2prot::TxnmsgSlice(x2::Txnmsg &txnmsg, u32 beg, u32 end, algo::ByteAry &buf) {
    x2::Txnmsg *ret = NULL;
    ary_RemoveAll(buf);
    if (beg < end && end <= TxnmsgSpan(txnmsg)) {
        ary_Addary(buf, algo::memptr((u8*)&txnmsg, sizeof(x2::Txnmsg)));
        u32 idx = 0;
        ind_beg(x2::Txnmsg_payload_curs, msg, txnmsg) {
            if (idx >= beg && idx < end) {
                ary_Addary(buf, algo::memptr((u8*)&msg, msg.length));
            }
            idx++;
        }ind_end;
        ret = (x2::Txnmsg*)buf.ary_elems;
        SeqShift(*ret, beg);
        ret->nmsg = u16(end - beg);
        ret->length = u32(ary_N(buf));
    }
    return ret;
}

// Write into DST the IDX-th message MSG of TXNMSG as a record of its own: TXNMSG's
// header with every present position advanced by IDX and nmsg one, then MSG's
// bytes.  DST is exactly TxnmsgOneLen(MSG) bytes, allocated by the caller where
// the record is to live.  Return the record written.  A reader taking a
// multi-message record one message at a time walks the payload once and calls
// this per kept message, copying each once; TxnmsgSlice would walk the payload
// once per message.
x2::Txnmsg *lib_x2prot::TxnmsgOneFmt(x2::Txnmsg &txnmsg, ams::MsgHeader &msg, u32 idx, algo::aryptr<u8> dst) {
    memcpy(dst.elems, &txnmsg, sizeof(x2::Txnmsg));
    memcpy(dst.elems + sizeof(x2::Txnmsg), &msg, msg.length);
    x2::Txnmsg *ret = (x2::Txnmsg*)dst.elems;
    SeqShift(*ret, idx);
    ret->nmsg = 1;
    ret->length = TxnmsgOneLen(msg);
    return ret;
}

// Append to BUF the withheld run of N messages of TXNMSG from index IDX on: TXNMSG's
// header with every present position advanced by IDX, nmsg N, and no message.  A
// reader that may not read those messages takes this record in their place, so its
// position moves past them and it is told nothing of them (TxnmsgWithheldQ).  It is
// the direct lane's form of the gateway's fetch, which leaves a withheld message out
// and moves the read past it.
void lib_x2prot::TxnmsgWithheldAppend(x2::Txnmsg &txnmsg, u32 idx, u32 n, algo::ByteAry &buf) {
    x2::Txnmsg *ret = (x2::Txnmsg*)ary_AllocN(buf, i32(sizeof(x2::Txnmsg))).elems;
    memcpy(ret, &txnmsg, sizeof(x2::Txnmsg));
    SeqShift(*ret, idx);
    ret->nmsg = u16(n);
    ret->length = u32(sizeof(x2::Txnmsg));
}

// TRUE when TXNMSG is a withheld run (TxnmsgWithheldAppend): it spans its positions and
// carries no message.
bool lib_x2prot::TxnmsgWithheldQ(x2::Txnmsg &txnmsg) {
    return txnmsg.length <= u32(sizeof(x2::Txnmsg));
}

// The length of the one-message record TxnmsgOneFmt makes of MSG.
u32 lib_x2prot::TxnmsgOneLen(ams::MsgHeader &msg) {
    return u32(sizeof(x2::Txnmsg) + msg.length);
}

// The position past the run TXNMSG covers on STREAM_ID: its first position there
// plus the positions it spans, or SeqNone when the record does not occupy the
// stream.  A cursor that consumed the record continues from here.
algo::SeqType lib_x2prot::RunEnd(x2::Txnmsg &txnmsg, x2::StreamId stream_id) {
    algo::SeqType first = StreamSeq(txnmsg, stream_id);
    return x2::SeqPresentQ(first) ? algo::SeqType(first.value + TxnmsgSpan(txnmsg)) : x2::SeqNone();
}

// The number of messages in RUN, a run of framed messages back to back.
u32 lib_x2prot::MsgCount(algo::memptr run) {
    u32 ret = 0;
    ind_beg(ams::MsgHeader_curs, msg, run) {
        (void)msg;
        ret++;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// TRUE when header name NAME fits the u16 length prefix of the canonical header
// form (HdrPairAppend).  A front end whose protocol refuses one record checks every
// name with it before it accepts the publish.
bool lib_x2prot::HdrNameFitQ(algo::strptr name) {
    return name.n_elems <= 65535;
}

// Append one header pair to OUT in the platform's canonical form: the name's
// length as a u16, the name, the value's length as a u32, the value.  Values are
// bytes, so a Kafka binary header value and a NATS text one are stored the same
// way, and a reader walks the pairs with HdrPairNext.  A name longer than its u16
// prefix holds (HdrNameFitQ) would make a reader split it into forged pairs, so such
// a pair is left out and the function returns false.  A JetStream publish and a Kafka
// produce refuse such a record; an MQTT property name carries a u16 prefix on the
// wire and always fits; a core NATS publish has no per-message refusal and stores the
// record without the pair, as it drops a malformed header line.
bool lib_x2prot::HdrPairAppend(algo::cstring &out, algo::strptr name, algo::strptr value) {
    bool ret = lib_x2prot::HdrNameFitQ(name);
    if (ret) {
        u16 nl = u16(name.n_elems);
        u32 vl = u32(value.n_elems);
        ch_Addary(out, algo::strptr((char*)&nl, 2));
        ch_Addary(out, name);
        ch_Addary(out, algo::strptr((char*)&vl, 4));
        ch_Addary(out, value);
    }
    return ret;
}

// Read the next header pair from HDR, canonical form, advancing HDR past it.  NAME
// and VALUE point into HDR.  FALSE when no whole pair remains, which ends a walk.
bool lib_x2prot::HdrPairNext(algo::strptr &hdr, algo::strptr &name, algo::strptr &value) {
    bool ok = false;
    if (hdr.n_elems >= 2) {
        u16 nl = *(u16*)hdr.elems;
        if (hdr.n_elems >= 2 + i64(nl) + 4) {
            name = algo::strptr(hdr.elems + 2, nl);
            u32 vl = *(u32*)(hdr.elems + 2 + nl);
            if (hdr.n_elems >= 2 + i64(nl) + 4 + i64(vl)) {
                value = algo::strptr(hdr.elems + 2 + nl + 4, vl);
                hdr = algo::RestFrom(hdr, 2 + i64(nl) + 4 + i64(vl));
                ok = true;
            }
        }
    }
    return ok;
}
