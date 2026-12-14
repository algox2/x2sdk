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
// Target: lib_prot (lib) -- Library covering all protocols
// Exceptions: NO
// Source: cpp/lib_prot/lib_prot.cpp
//

#include "include/algo.h"
#include "include/lib_prot.h"
#include "include/gen/x2_gen.h"
#include "include/gen/x2_gen.inl.h"

// -----------------------------------------------------------------------------

// Print ROW in Dewey form part[.stream[.lane]]: an absent axis prints as "x" and
// absent trailing axes are omitted (e.g. "2.x.3" is lane 3 of partition 2, "x.7"
// a partition-less stream; a null id prints as "x").
void x2::StreamId_Print(x2::StreamId row, algo::cstring &str) {
    if (PartPresentQ(row)) {
        str << part_Get(row);
    } else {
        str << "x";
    }
    if (StreamPresentQ(row) || LanePresentQ(row)) {
        if (StreamPresentQ(row)) {
            str << "." << stream_Get(row);
        } else {
            str << ".x";
        }
    }
    if (LanePresentQ(row)) {
        str << "." << lane_Get(row);
    }
}

// True when tok is a decimal number.
static bool AxisQ(strptr tok) {
    bool retval = elems_N(tok) > 0;
    frep_(i, elems_N(tok)) {
        retval = retval && tok[i] >= '0' && tok[i] <= '9';
    }
    return retval;
}

// Read ROW from Dewey form part[.stream[.lane]]: "x" and missing trailing axes
// read as absent.  A present axis is decimal digits that fit strictly under its
// all-ones absent value (widths 12/42/10).  At most three axes; empty input and a
// trailing "." are rejected.
bool x2::StreamId_ReadStrptrMaybe(x2::StreamId &row, strptr in) {
    x2::StreamId id;// the null id: every axis starts absent
    algo::strptr rest = in;
    algo::strptr tok;
    u64 val = 0;
    bool retval = elems_N(in) > 0 && in[elems_N(in) - 1] != '.';
    if (retval) {
        algo::NextSep(rest, '.', tok);
        if (tok != "x") {
            retval = AxisQ(tok) && u64_ReadStrptrMaybe(val, tok) && val < u64(x2::PartNone());
            part_Set(id, u16(val));
        }
    }
    if (retval && elems_N(rest) > 0) {
        algo::NextSep(rest, '.', tok);
        if (tok != "x") {
            retval = AxisQ(tok) && u64_ReadStrptrMaybe(val, tok) && val < x2::StreamNone();
            stream_Set(id, val);
        }
    }
    if (retval && elems_N(rest) > 0) {
        algo::NextSep(rest, '.', tok);
        if (tok != "x") {
            retval = AxisQ(tok) && u64_ReadStrptrMaybe(val, tok) && val < u64(x2::LaneNone());
            lane_Set(id, u16(val));
        }
    }
    retval = retval && elems_N(rest) == 0;// at most three axes
    if (retval) {
        row = id;
    }
    return retval;
}

// -----------------------------------------------------------------------------

// Print ROW, the address of a record of the llt store, as <part>.<stream>@<seq>,
// the form x2.SeqmsgId prints; a row naming no stream (the null stream id)
// prints nothing.
void report::llt_seqmsgid_Print(report::llt_seqmsgid row, algo::cstring &str) {
    if (x2::IdPresentQ(row.stream_id)) {
        x2::StreamId_Print(row.stream_id, str);
        str << "@" << row.seq;
    }
}

// Read ROW from IN, the form llt_seqmsgid_Print writes: the empty string is no
// record; else <part>.<stream>@<seq>, the stream id with both axes and no lane,
// each decimal, and a seq from 0.  False, ROW untouched, for anything else: a
// bare <n>@<seq> (the id of an unmigrated repo), the null stream x@<n> of a
// segment never stored, or a lane.
bool report::llt_seqmsgid_ReadStrptrMaybe(report::llt_seqmsgid &row, algo::strptr in) {
    report::llt_seqmsgid id;
    algo::strptr stream(algo::Pathcomp(in, "@LL"));
    algo::strptr seq(algo::Pathcomp(in, "@LR"));
    algo::strptr part(algo::Pathcomp(stream, ".LL"));
    algo::strptr num(algo::Pathcomp(stream, ".LR"));
    bool retval = elems_N(in) == 0;
    if (!retval) {
        retval = algo::FindChar(in, '@') >= 0 && algo::FindChar(stream, '.') >= 0;
        retval = retval && AxisQ(part) && AxisQ(num) && AxisQ(seq);
        retval = retval && x2::StreamId_ReadStrptrMaybe(id.stream_id, stream);
        retval = retval && x2::PartPresentQ(id.stream_id) && x2::StreamPresentQ(id.stream_id) && !x2::LanePresentQ(id.stream_id);
        retval = retval && i64_ReadStrptrMaybe(id.seq, seq);
    }
    if (retval) {
        row = id;
    }
    return retval;
}

// -----------------------------------------------------------------------------

// The key under which a cut member keeps its map on its own state stream: one KV
// record, replaced whole on every commit.  The checkpointing client, the Kafka
// gateway and the committer answering a map request all name it through this
// function, so a mismatch cannot read as an empty map.
algo::strptr x2::CutMapKey() {
    return algo::strptr("offset");
}

// The key under which a Kafka consumer group keeps its offset metadata beside its
// map: one x2.OffsetMetaMsg per partition that carries a leader epoch or
// metadata string.  The gateway writes it with the map and reads it back with it.
algo::strptr x2::OffsetMetaKey() {
    return algo::strptr("offset-meta");
}

// Return the key of the row PARENT carries, x2.SsimMsg.pkey: the tuple's type tag,
// a colon, and its first attribute's value, the primary key of every ssim row, so
// `x2db.path path:/sys/cmd ...` is keyed `x2db.path:/sys/cmd`.  An insert, a
// replace and a del of one row reach one slot; the committer indexes the row, and
// a gateway delivers it, under this key.  A tuple with no attribute gives an
// empty key.  ignore:bigret -- amc declares a cppfunc getter to return its field's
// type, and a key of any length is a cstring.
algo::cstring x2::pkey_Get(x2::SsimMsg &parent) {
    algo::strptr data = x2::data_Getary(parent);
    algo::Attr_curs curs;
    algo::Attr_curs_Reset(curs, data);
    algo::Attr_curs_Next(curs);// step over the type tag, a bare token with no name
    algo::strptr tag = curs.valid ? algo::GetTypeTag(data) : algo::strptr();
    algo::cstring ret;
    if (curs.valid) {
        ret << tag << ':' << curs.value;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// The begin hook of the allocator GetWrapAlloc returns: take LEN bytes plus
// WRAP.prefix from the allocator WRAP wraps, remember the block as WRAP.msg, and
// return the address past the prefix, where the message is formatted.  NULL when
// the wrapped allocator has no room, or the prefix or the total would not fit a
// frame length (a negative prefix is one that did not).
static void *WrapallocBegin(lib_prot::Wrapalloc &wrap, i32 len) {
    i64 total = i64(wrap.prefix) + len;
    void *block = wrap.prefix >= 0 && total <= 0x7fffffff ? wrap.alloc.begin(wrap.alloc.ctx, i32(total)) : NULL;
    wrap.msg = (ams::MsgHeader*)block;
    return block ? (u8*)block + wrap.prefix : NULL;
}

// The end hook of the allocator GetWrapAlloc returns.  The message of LEN bytes
// at MSG is in place; the block WRAP began is finished by whoever formats the
// wrapper ahead of the message.
static void WrapallocEnd(lib_prot::Wrapalloc &wrap, void *msg, i32 len) {
    (void)wrap;
    (void)msg;
    (void)len;
}

// Set up WRAP to reserve PREFIX bytes ahead of a message and return the allocator
// to format that message through.  The message lands at the tail of one block
// taken from ALLOC, and WRAP.msg names the block.  The caller then formats the
// wrapper into the prefix and hands the block to ALLOC's end hook (KeyedMsgWrap
// does both for an x2.KeyedMsg).  The end hook runs only after the wrapper is
// written, so a message ALLOC could not place leaves no half-finished block.
algo::Alloc x2::GetWrapAlloc(lib_prot::Wrapalloc &wrap, const algo::Alloc &alloc, i32 prefix) {
    wrap.alloc = alloc;
    wrap.prefix = prefix;
    wrap.msg = NULL;
    algo::Alloc ret;
    ret.ctx = &wrap;
    ret.begin = algo::BeginAllocFcn(WrapallocBegin);
    ret.end = algo::EndAllocFcn(WrapallocEnd);
    return ret;
}

// The allocator to format through the message an x2.KeyedMsg carrying KEY wraps:
// GetWrapAlloc on WRAP and ALLOC with the wrapper's fixed part and KEY as the
// prefix.  KeyedMsgWrap finishes the block.  A KEY too long for a frame makes a
// prefix of -1, which the allocator refuses.
algo::Alloc x2::GetKeyedWrapAlloc(lib_prot::Wrapalloc &wrap, const algo::Alloc &alloc, algo::strptr key) {
    i64 prefix = i64(sizeof(x2::KeyedMsg)) + ch_N(key);
    return GetWrapAlloc(wrap, alloc, prefix <= 0x7fffffff ? i32(prefix) : -1);
}

// Write the x2.KeyedMsg wrapper carrying EXPIRES, FLAGS and KEY into the prefix
// WRAP reserved ahead of BODY, the message formatted through
// GetKeyedWrapAlloc(WRAP, .., KEY), and hand the finished block to the allocator
// WRAP wraps.  Return the wrapper.  It is written after the body because its
// length is known only once the body is formatted.
x2::KeyedMsg *x2::KeyedMsgWrap(lib_prot::Wrapalloc &wrap, algo::UnTime expires, x2::KeyedFlags flags, algo::strptr key, ams::MsgHeader &body) {
    x2::KeyedMsg *keyed = (x2::KeyedMsg*)wrap.msg;
    i32 len = wrap.prefix + i32(body.length);
    keyed->type = ams_MsgHeader_type_x2_KeyedMsg;
    keyed->length = u32(len);
    keyed->expires = expires;
    keyed->flags = flags;
    memcpy(key_Addr(*keyed), key.elems, ch_N(key));
    keyed->key_end = u32(ch_N(key));
    if (wrap.alloc.end) {
        wrap.alloc.end(wrap.alloc.ctx, keyed, len);
    }
    return keyed;
}

// Return the allocator to format through the message an x2.EventTimeMsg wraps:
// GetWrapAlloc on WRAP and ALLOC with the wrapper's fixed part as the prefix.
// ALLOC may itself be a wrap allocator, so a dated body nests under a key.
// EventTimeMsgWrap finishes the block.
algo::Alloc x2::GetEventTimeWrapAlloc(lib_prot::Wrapalloc &wrap, const algo::Alloc &alloc) {
    return GetWrapAlloc(wrap, alloc, i32(sizeof(x2::EventTimeMsg)));
}

// Write the x2.EventTimeMsg wrapper carrying EVENT_TIME into the prefix WRAP
// reserved ahead of BODY, the message formatted through
// GetEventTimeWrapAlloc(WRAP, ..), and hand the finished block to the allocator
// WRAP wraps.  Return the wrapper.
x2::EventTimeMsg *x2::EventTimeMsgWrap(lib_prot::Wrapalloc &wrap, algo::UnTime event_time, ams::MsgHeader &body) {
    x2::EventTimeMsg *dated = (x2::EventTimeMsg*)wrap.msg;
    i32 len = wrap.prefix + i32(body.length);
    dated->type = ams_MsgHeader_type_x2_EventTimeMsg;
    dated->length = u32(len);
    dated->event_time = event_time;
    if (wrap.alloc.end) {
        wrap.alloc.end(wrap.alloc.ctx, dated, len);
    }
    return dated;
}

// Allocate from ALLOC the message a key-value write stores: an x2.KeyedMsg
// carrying EXPIRES and FLAGS around an x2.RawMsg whose data is VALUE, indexed
// under KEY.  A key query reads the same shape back.  Return NULL when ALLOC has
// no room.
x2::KeyedMsg *x2::AllocKeyedRecord(const algo::Alloc &alloc, algo::UnTime expires, x2::KeyedFlags flags, algo::strptr key, algo::strptr value) {
    lib_prot::Wrapalloc wrap;
    x2::RawMsg *record = x2::RawMsg_FmtAlloc(x2::GetKeyedWrapAlloc(wrap, alloc, key), algo::strptr_ToMemptr(value));
    return record ? x2::KeyedMsgWrap(wrap, expires, flags, key, Castbase(*record)) : NULL;
}

// Whether every keyed message among RECORDS, the framed messages of one publish,
// wraps at most one message, and RECORDS hold an x2.KafkaBatchMsg or an x2.KafkaMarkerMsg only
// when BATCHOK.
// A keyed message carries zero or one payload message
// (zero for a tombstone or a key-query miss); its payload field is a Varlen
// because amc admits no Opt behind a Varlen key, so this function checks the
// bound.  Every reader takes the first message the key wraps, so a second one
// would be stored and shown by no reader.  A Kafka consumer gets a stored batch
// verbatim, and a batch's header and a marker say whose records are a transaction's and how it
// ended, so only the Kafka broker, which validated the batch, stores one (BATCHOK).
bool x2::KeyedShapeOkQ(algo::memptr records, bool batchok) {
    bool ok = true;
    ams::MsgHeader_curs curs;
    ams::MsgHeader_curs_Reset(curs, records);
    for (; ok && ams::MsgHeader_curs_ValidQ(curs); ams::MsgHeader_curs_Next(curs)) {
        ams::MsgHeader &msg = *ams::MsgHeader_curs_Access(curs);
        x2::KeyedMsg *keyed = x2::KeyedMsg_Castdown(msg);
        ok = (!keyed || x2::KeyedPayloadN(*keyed) <= 1) && (batchok || (!x2::KafkaBatchMsg_Castdown(msg) && !x2::KafkaMarkerMsg_Castdown(msg)));
    }
    return ok;
}

// True when RECORDS, the bytes of one publish, hold a time marker.  Only the
// appender that sequences a stream can say that nothing earlier follows on it, so
// a publisher may not send one.
bool x2::TimeMarkerQ(algo::memptr records) {
    bool ret = false;
    ams::MsgHeader_curs curs;
    ams::MsgHeader_curs_Reset(curs, records);
    for (; !ret && ams::MsgHeader_curs_ValidQ(curs); ams::MsgHeader_curs_Next(curs)) {
        ret = x2::TimeMarkerMsg_Castdown(*ams::MsgHeader_curs_Access(curs)) != NULL;
    }
    return ret;
}
