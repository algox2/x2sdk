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

// The message of TXNMSG's payload that starts at position IDX, counted from zero, or NULL
// when the record spans fewer positions or IDX falls inside a message spanning many (a
// Kafka batch).
ams::MsgHeader *lib_x2prot::TxnmsgMsg(x2::Txnmsg &txnmsg, u32 idx) {
    ams::MsgHeader *ret = NULL;
    u32 i = 0;
    ind_beg(x2::Txnmsg_payload_curs, msg, txnmsg) {
        if (!ret && i == idx) {
            ret = &msg;
        }
        i += MsgCount(algo::memptr((u8*)&msg, msg.length));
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

// Write into BUF a record carrying TXNMSG's positions [BEG, END) and return it:
// TXNMSG's header with every present position advanced by BEG and nmsg set to
// END-BEG, then the messages covering them back to back.  CURS, a cursor of TXNMSG's
// payload, points at the message starting at position BEG, so a caller cutting a record
// into many pieces walks it once: O(END-BEG).  BEG at or past END, END past the record's
// span, or END inside a message spanning many positions (a Kafka batch) yields NULL and
// leaves BUF empty.
x2::Txnmsg *lib_x2prot::TxnmsgSliceAt(x2::Txnmsg &txnmsg, x2::Txnmsg_payload_curs curs, u32 beg, u32 end, algo::ByteAry &buf) {
    x2::Txnmsg *ret = NULL;
    ary_RemoveAll(buf);
    u32 pos = beg;
    bool ok = beg < end && end <= TxnmsgSpan(txnmsg);
    if (ok) {
        ary_Addary(buf, algo::memptr((u8*)&txnmsg, sizeof(x2::Txnmsg)));
        for (; x2::Txnmsg_payload_curs_ValidQ(curs) && pos < end; x2::Txnmsg_payload_curs_Next(curs)) {
            ams::MsgHeader &msg = x2::Txnmsg_payload_curs_Access(curs);
            ary_Addary(buf, algo::memptr((u8*)&msg, msg.length));
            pos += MsgCount(algo::memptr((u8*)&msg, msg.length));
        }
    }
    if (ok && pos == end) {
        ret = (x2::Txnmsg*)buf.ary_elems;
        SeqShift(*ret, beg);
        ret->nmsg = u16(end - beg);
        ret->length = u32(ary_N(buf));
    } else {
        ary_RemoveAll(buf);
    }
    return ret;
}

// Write into BUF a record carrying TXNMSG's positions [BEG, END) and return it, as
// TxnmsgSliceAt does, or NULL, BUF empty, when BEG falls inside a message spanning many
// positions.  A record of many messages is served this way to a reader whose range begins
// or ends inside it.  O(END): the walk starts at the first message.
x2::Txnmsg *lib_x2prot::TxnmsgSlice(x2::Txnmsg &txnmsg, u32 beg, u32 end, algo::ByteAry &buf) {
    x2::Txnmsg_payload_curs curs;
    x2::Txnmsg_payload_curs_Reset(curs, txnmsg);
    u32 pos = 0;
    while (x2::Txnmsg_payload_curs_ValidQ(curs) && pos < beg) {
        ams::MsgHeader &msg = x2::Txnmsg_payload_curs_Access(curs);
        pos += MsgCount(algo::memptr((u8*)&msg, msg.length));
        x2::Txnmsg_payload_curs_Next(curs);
    }
    x2::Txnmsg *ret = pos == beg ? lib_x2prot::TxnmsgSliceAt(txnmsg, curs, beg, end, buf) : NULL;
    if (!ret) {
        ary_RemoveAll(buf);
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

// The number of positions RUN, a run of framed messages back to back, spans: one per message,
// and an x2.KafkaBatchMsg one per Kafka record it keeps.
u32 lib_x2prot::MsgCount(algo::memptr run) {
    u32 ret = 0;
    ind_beg(ams::MsgHeader_curs, msg, run) {
        x2::KafkaBatchMsg *batch = x2::KafkaBatchMsg_Castdown(*msg);
        ret += batch ? u32(batch->nrec) : 1;
    }ind_end;
    return ret;
}

// Format one record into ALLOC from VALUE and the optional SUBJECT, REPLY, MSGID, HDR, KEY,
// EXPIRES and EVENT_TIME.
// The body is an `x2.RawMsg` for a value alone, else an `x2.NatsRecord`; KEYED wraps it in an
// `x2.KeyedMsg`, and is explicit because an empty key is valid.
// The producer decides whether a record is keyed, never the key's length: a Kafka record with a
// present, empty key is keyed. A keyed message wraps at most one message, and the produce drain
// answers a produce that breaks this Bad_message_shape. The keyed body is formatted straight into
// the wrapper's tail (x2::GetKeyedWrapAlloc), so a keyed store costs the one allocation an unkeyed
// one costs.
void lib_x2prot::RecordFmtAlloc(const algo::Alloc &alloc, algo::UnTime expires, x2::KeyedFlags flags, strptr subject, strptr reply, strptr msgid, bool keyed, strptr key, strptr value, strptr hdr, algo::UnTime event_time DFLTVAL(algo::UnTime())) {
    bool nats = ch_N(subject) || ch_N(reply) || ch_N(msgid) || ch_N(hdr);
    bool dated = event_time.value != 0;
    // Format a wrapped body straight into its wrappers' tail: each wrap allocator leaves room ahead of
    // its body, and the wrappers are written inside out once the body's length is known.
    lib_prot::Wrapalloc wrap;
    algo::Alloc keyalloc = keyed ? x2::GetKeyedWrapAlloc(wrap, alloc, key) : alloc;
    lib_prot::Wrapalloc datewrap;
    algo::Alloc bodyalloc = dated ? x2::GetEventTimeWrapAlloc(datewrap, keyalloc) : keyalloc;
    ams::MsgHeader *body = NULL;
    if (nats) {
        x2::NatsRecord *nrec = x2::NatsRecord_FmtAlloc(bodyalloc, keyed ? algo::UnTime() : expires, subject, msgid, value, hdr, reply);
        body = nrec ? &Castbase(*nrec) : NULL;
    } else {
        x2::RawMsg *rec = x2::RawMsg_FmtAlloc(bodyalloc, algo::strptr_ToMemptr(value));
        body = rec ? &Castbase(*rec) : NULL;
    }
    x2::EventTimeMsg *datedmsg = dated && body ? x2::EventTimeMsgWrap(datewrap, event_time, *body) : NULL;
    ams::MsgHeader *stored = datedmsg ? &Castbase(*datedmsg) : body;
    if (keyed && stored) {
        x2::KeyedMsgWrap(wrap, expires, flags, key, *stored);
    }
}

// Append to KEYTAB the entry of one Kafka record for x2.KafkaBatchMsg.keytab: a varint, 0 for
// a record with no key (KEYED false), else the length of KEY doubled, plus TOMB, plus one, then
// KEY.  TOMB says the record's value is null, which deletes the key.
void lib_x2prot::KeytabAppend(algo::ByteAry &keytab, bool keyed, strptr key, bool tomb) {
    algo::EncodeVLCLEU32(keytab, keyed ? u32(ch_N(key)) * 2 + u32(tomb) + 1 : 0);
    if (keyed) {
        ary_Addary(keytab, strptr_ToMemptr(key));
    }
}

// TRUE when TXNMSG's payload holds an x2.KafkaBatchMsg, a Kafka batch kept as produced.
bool lib_x2prot::TxnmsgBatchQ(x2::Txnmsg &txnmsg) {
    bool ret = false;
    ind_beg(x2::Txnmsg_payload_curs, msg, txnmsg) {
        ret = ret || x2::KafkaBatchMsg_Castdown(msg) != NULL;
    }ind_end;
    return ret;
}

// Return TXNMSG with each x2.KafkaBatchMsg of its payload replaced by one message per Kafka
// record: an x2.KeyedMsg of the record's key, the delete flag its tombstone, and no payload,
// or for a record with no key an empty x2.RawMsg.  Build it in BUF; a record holding no batch
// is returned as itself.  The i-th message of the result sits at the i-th position, so the
// store indexes and compacts the batch's keys and inflates nothing (x2.KafkaBatchMsg.keytab).
x2::Txnmsg *lib_x2prot::TxnmsgKeyStubs(x2::Txnmsg &txnmsg, algo::ByteAry &buf) {
    x2::Txnmsg *ret = &txnmsg;
    if (TxnmsgBatchQ(txnmsg)) {
        ary_RemoveAll(buf);
        ary_Addary(buf, algo::memptr((u8*)&txnmsg, sizeof(x2::Txnmsg)));
        ind_beg(x2::Txnmsg_payload_curs, msg, txnmsg) {
            x2::KafkaBatchMsg *kbatch = x2::KafkaBatchMsg_Castdown(msg);
            algo::memptr keytab = kbatch ? keytab_Getary(*kbatch) : algo::memptr();
            for (u32 i = 0; kbatch && i < kbatch->nrec; i++) {
                u32 word = 0;
                algo::memptr key;
                // a keytab the broker wrote decodes whole; a short one gives its remaining records no key
                bool keyed = algo::DecodeVLCLEU32(keytab, word);
                keyed = keyed && word > 0;
                keyed = keyed && algo::DecodeNBytes(keytab, i64((word - 1) / 2), key);
                if (keyed) {
                    x2::KeyedFlags flags;
                    del_Set(flags, (word - 1) % 2 == 1);
                    x2::KeyedMsg_FmtAlloc(ary_GetAllocAppend(buf), algo::UnTime(), flags, algo::memptr_ToStrptr(key), algo::memptr());
                } else {
                    x2::RawMsg_FmtAlloc(ary_GetAllocAppend(buf), algo::memptr());
                }
            }
            if (!kbatch) {
                ary_Addary(buf, algo::memptr((u8*)&msg, msg.length));
            }
        }ind_end;
        ret = (x2::Txnmsg*)buf.ary_elems;
        ret->length = u32(ary_N(buf));
    }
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
