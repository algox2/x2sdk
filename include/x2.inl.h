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
// Header: include/x2.inl.h
//

#pragma once
// Coordinate axis accessors: absent values, presence tests, and container
// projections of x2.StreamId.  All-ones marks absence on every axis and
// every position; each function is a few instructions.
// The "absent" value of the partition axis: all ones (12 bits).  Zero
// cannot serve -- partition 0 is valid -- so all-ones marks absence on
// every axis and every position, matching SeqNone.

inline u16 x2::PartNone() {
    return u16((1u<<12)-1);
}

// The "absent" value of the stream axis: all ones (42 bits).
inline u64 x2::StreamNone() {
    return (1ULL<<42)-1;
}

// The "absent" value of the lane axis: all ones (10 bits).
inline u16 x2::LaneNone() {
    return u16((1u<<10)-1);
}

// True when ID carries a partition axis.
inline bool x2::PartPresentQ(x2::StreamId id) {
    return part_Get(id) != x2::PartNone();
}

// True when ID carries a stream axis.
inline bool x2::StreamPresentQ(x2::StreamId id) {
    return stream_Get(id) != x2::StreamNone();
}

// True when ID carries a lane axis.
inline bool x2::LanePresentQ(x2::StreamId id) {
    return lane_Get(id) != x2::LaneNone();
}

// True when ID names a partition container: the part axis alone is present.
inline bool x2::PartQ(x2::StreamId id) {
    return PartPresentQ(id) && !StreamPresentQ(id) && !LanePresentQ(id);
}

// True when ID names a lane container (P.x.L): the lane axis is present and
// the stream axis is absent.  An ephemeral write handle carries both.
inline bool x2::LaneQ(x2::StreamId id) {
    return LanePresentQ(id) && !StreamPresentQ(id);
}

// The null id: every axis absent.  Zero cannot serve as null -- 0.0.0 is a
// valid record coordinate (partition 0, stream 0, lane 0).
inline x2::StreamId x2::IdNone() {
    return x2::StreamId(~0ULL);
}

// True when ID names something -- at least one axis is present.
inline bool x2::IdPresentQ(x2::StreamId id) {
    return id.value != ~0ULL;
}

// The "no position" sequence value: an axis whose position this value
// occupies has not been assigned one (a claim's part/stream axes, a
// laneless record's lane axis).  Zero cannot serve -- seq 0 is a valid
// position -- so all-ones marks absence, the same convention the coordinate
// axes use, matching ContainerSeq's no-match return.
inline algo::SeqType x2::SeqNone() {
    return algo::SeqType(-1ULL);
}

// True when SEQ is an assigned position (not SeqNone).  A Txnmsg is
// sequenced iff its part_seq is present; a claim carries only its lane
// position.
inline bool x2::SeqPresentQ(algo::SeqType seq) {
    return seq != x2::SeqNone();
}

// Return the partition container of ID: stream and lane axes absent.
inline x2::StreamId x2::PartOf(x2::StreamId id) {
    x2::StreamId ret;
    part_Set(ret, part_Get(id));
    return ret;
}

// Return the stream container of ID: lane axis absent.  An id with no
// stream axis reduces to its partition container.
inline x2::StreamId x2::StreamOf(x2::StreamId id) {
    x2::StreamId ret;
    part_Set(ret, part_Get(id));
    stream_Set(ret, stream_Get(id));
    return ret;
}

// Return the lane container of ID: stream axis absent.  An id with no
// lane axis reduces to its partition container.
inline x2::StreamId x2::LaneOf(x2::StreamId id) {
    x2::StreamId ret;
    part_Set(ret, part_Get(id));
    lane_Set(ret, lane_Get(id));
    return ret;
}

// Return the container that sequences ID -- the record's log: its
// partition when the partition axis is present, else the stream itself (a
// stream outside any partition is its own log).
inline x2::StreamId x2::LogOf(x2::StreamId id) {
    return PartPresentQ(id) ? PartOf(id) : StreamOf(id);
}

// The message KEYED wraps, or NULL when it wraps none.  A tombstone and a
// key-query miss carry a key and no payload.
inline ams::MsgHeader *x2::GetKeyedPayload(x2::KeyedMsg &keyed) {
    x2::KeyedMsg_payload_curs curs;
    KeyedMsg_payload_curs_Reset(curs, keyed);
    return KeyedMsg_payload_curs_ValidQ(curs) ? &KeyedMsg_payload_curs_Access(curs) : NULL;
}

// The message HEADERS carries, or NULL when it carries none.
inline ams::MsgHeader *x2::GetHeadersPayload(x2::HeadersMsg &headers) {
    x2::HeadersMsg_payload_curs curs;
    HeadersMsg_payload_curs_Reset(curs, headers);
    return HeadersMsg_payload_curs_ValidQ(curs) ? &HeadersMsg_payload_curs_Access(curs) : NULL;
}

// The number of messages KEYED wraps: zero for a tombstone or a key-query
// miss, one for every keyed record a front end stores, and more only in a
// publish the gateway refuses (KeyedShapeOkQ).
inline i32 x2::KeyedPayloadN(x2::KeyedMsg &keyed) {
    i32 n = 0;
    ind_beg(x2::KeyedMsg_payload_curs, payload, keyed) {
        (void)payload;
        n++;
    }ind_end;
    return n;
}

// Return the x2.EventTimeMsg of the stored payload MSG, under its key when it
// is keyed, or NULL when its publisher stated no event time.
inline x2::EventTimeMsg *x2::GetEventTimeMsg(ams::MsgHeader &msg) {
    x2::KeyedMsg *keyed = x2::KeyedMsg_Castdown(msg);
    ams::MsgHeader *body = keyed ? GetKeyedPayload(*keyed) : &msg;
    return body ? x2::EventTimeMsg_Castdown(*body) : NULL;
}

// Return the body of a stored payload MSG: the message under its KeyedMsg and
// its EventTimeMsg, either of which may be absent, or NULL for a tombstone.
// The key wraps outermost, since the store indexes it, and the event time
// wraps the body it dates.
inline ams::MsgHeader *x2::GetStoredBody(ams::MsgHeader &msg) {
    x2::EventTimeMsg *dated = GetEventTimeMsg(msg);
    x2::KeyedMsg *keyed = x2::KeyedMsg_Castdown(msg);
    return dated ? payload_Get(*dated) : keyed ? GetKeyedPayload(*keyed) : &msg;
}

// Return the event time the publisher of the stored payload MSG set on it, or
// DFLT when MSG carries none.  A message carries an event time only when its
// publisher stated one.
inline algo::UnTime x2::GetEventTime(ams::MsgHeader &msg, algo::UnTime dflt) {
    x2::EventTimeMsg *dated = GetEventTimeMsg(msg);
    return dated ? dated->event_time : dflt;
}

// The bits PERM grants and the bits it denies.  Tokens are read left to right,
// so a letter's verdict is the sign of the last token naming it.
inline void x2::ParseAclPerm(algo::strptr perm, x2::Perm &grant, x2::Perm &deny) {
    grant.value = 0;
    deny.value = 0;
    bool plus = true;
    for (int i = 0; i < ch_N(perm); ++i) {
        char c = perm.elems[i];
        x2::Perm bit;
        if (c == '+') {
            plus = true;
        } else if (c == '-') {
            plus = false;
        } else if (c == 'r') {
            read_Set(bit, true);
        } else if (c == 'w') {
            write_Set(bit, true);
        } else if (c == 'c') {
            create_Set(bit, true);
        }
        if (plus) {
            grant.value |= bit.value;
        } else {
            deny.value |= bit.value;
        }
    }
}

// TRUE when PERM is a perm ParseAclPerm reads whole: groups of the letters r, w and c,
// each group after the first opened by + or -, the first one signed or not ("r",
// "+rw-c").  Any other character, a sign with no letter after it, or an empty PERM
// makes it false, so a value that holds a second principal:perm pair is no perm.
inline bool x2::AclPermQ(algo::strptr perm) {
    bool ok = ch_N(perm) > 0;
    bool need_letter = false;
    for (int i = 0; i < ch_N(perm); ++i) {
        char c = perm.elems[i];
        if (c == 'r' || c == 'w' || c == 'c') {
            need_letter = false;
        } else if (c == '+' || c == '-') {
            ok = ok && !need_letter;
            need_letter = true;
        } else {
            ok = false;
        }
    }
    return ok && !need_letter;
}

// The permission one level down, given PREV at the parent level and the GRANT
// and DENY that level declares.  A deny clears only a bit no grant at the same
// level names, so accumulating root to leaf carries a grant to every path below.
inline x2::Perm x2::AclPermDescend(x2::Perm prev, x2::Perm grant, x2::Perm deny) {
    x2::Perm next;
    next.value = (prev.value | grant.value) & ~(deny.value & ~grant.value);
    return next;
}

// True when NAME, the basename of a stream, names a partition: "part-<N>", N a run of
// digits.  A partition is storage, which the gateway opens to root alone, whatever its ACL.
inline bool x2::PartitionNameQ(algo::strptr name) {
    algo::strptr pfx("part-");
    u32 idx = 0;
    return ch_N(name) > ch_N(pfx) && algo::StartsWithQ(name, pfx)
        && u32_ReadStrptrMaybe(idx, ch_RestFrom(name, ch_N(pfx)));
}

// The letters of PERM in the order read, write, create.  A caller that must not
// offer one of the verbs clears that bit first.
inline algo::Smallstr20 x2::AclPermStr(x2::Perm perm) {
    algo::tempstr buf;
    if (read_Get(perm)) {
        buf << "r";
    }
    if (write_Get(perm)) {
        buf << "w";
    }
    if (create_Get(perm)) {
        buf << "c";
    }
    algo::Smallstr20 ret(buf);
    return ret;
}
