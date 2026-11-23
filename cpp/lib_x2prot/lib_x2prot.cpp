// Copyright (C) 2025-2026 AlgoX2 Corp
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
// Source: cpp/lib_x2prot/lib_x2prot.cpp
//

#include "include/algo.h"
#include "include/lib_x2prot.h"
#include "include/lib_prot.h"
#include "include/gen/x2_gen.h"
#include "include/gen/x2_gen.inl.h"

// -----------------------------------------------------------------------------

// Recover the logical stream id from STREAM_ID by setting its lane axis absent,
// the inverse of EphemeralId.  Every consumer that needs the stream of a write
// handle strips it here.
x2::StreamId lib_x2prot::StripEphemeralId(x2::StreamId stream_id) {
    lane_Set(stream_id, x2::LaneNone());
    return stream_id;
}

// Form the ephemeral write-handle id for STREAM_ID: the stream id with the lane
// axis set to LANE, the issuing node.  The gateway stamps a client's write handle
// this way so its produce, sync and close barriers name the handle.  No stream
// carries both a stream and a lane axis, so a handle id collides with none; its
// lane is the one the submissions ride when the appender is remote.
x2::StreamId lib_x2prot::EphemeralId(x2::StreamId stream_id, u16 lane) {
    lane_Set(stream_id, lane);
    return stream_id;
}

// TRUE if STREAM_ID is an ephemeral write handle: both the stream and lane axes
// present, which no stream has.
bool lib_x2prot::EphemeralQ(x2::StreamId stream_id) {
    return x2::StreamPresentQ(stream_id) && x2::LanePresentQ(stream_id);
}

// The X2 User-Gateway protocol signature this binary speaks, as the digest the
// connect messages carry.  Every process that links this library dispatches on
// lib_x2prot.Client, so a zero answer is a build fault: the table was not loaded.
algo::Signature lib_x2prot::GetClientSignature() {
    algo::Signature signature = algo_lib::GetDispsig(lib_x2prot::dmmeta_dispatch_lib_x2prot_Client);
    vrfy_(!algo::NullSignatureQ(signature));
    return signature;
}

// Return the X2 protocol version this binary speaks, the version of namespace x2
// in dmmeta.nsversion.
x2::Protover lib_x2prot::GetProtover() {
    x2::Protover protover;
    protover.major = x2::Nsversion_major;
    protover.minor = x2::Nsversion_minor;
    return protover;
}

// Decide whether a gateway of protocol version OWN and signature OWN_SIGNATURE
// serves a client of PROTOVER and SIGNATURE (null when it has none).  Return true
// for a client with the gateway's major and a minor at most its own.  A client at
// the gateway's version whose non-null signature differs was built from a schema
// that changed without a new version, and is refused.  On refusal, append to TEXT
// a reason that names both versions.
bool lib_x2prot::CheckProtover(x2::Protover own, algo::Signature own_signature, x2::Protover protover, algo::Signature signature, cstring &text) {
    bool ok = false;
    if (protover.major != own.major || protover.minor > own.minor) {
        text << "Client protocol version " << protover << " unsupported; this gateway accepts "
             << own.major << ".0.." << own;
    } else if (protover.minor == own.minor && !algo::NullSignatureQ(signature)
               && !(signature == own_signature)) {
        text << "Client protocol signature differs from this gateway's at version " << own
             << "; the client was built from another schema at the same version";
    } else {
        ok = true;
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Allow setting TARGET, but only once.
// NULL -> NULL : true
// NULL -> !NULL : true, store
// !NULL -> NULL : true
// !NULL -> !NULL == : true
// !NULL -> !NULL != : false
bool lib_x2prot::LockFsid(algo::Uuid &target, const algo::Uuid &fsid) {
    bool ret = true;
    if (NullUuidQ(target)) {
        target = fsid;
    } else if (!NullUuidQ(fsid)) {
        ret = target == fsid;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Lock TARGET to the identity FSID spells, for a caller holding the text form.
// An unparseable spelling is refused, since a caller that named an fsid meant to
// name one.  The empty string is the caller who named none.
bool lib_x2prot::LockFsid(algo::Uuid &target, algo::strptr fsid) {
    algo::Uuid uuid;
    bool ret = true;
    if (ch_N(fsid)) {
        ret = Uuid_ReadStrptrMaybe(uuid,fsid);
        if (ret) {
            ret = LockFsid(target,uuid);
        }
    }
    return ret;
}

// Bytes of a node cache budget of TOTAL_BYTES that one of the NTXN txns on the
// node holds: the budget divided evenly among them.
// One figure sizes both a txn's cache and its memory reservation, because a txn
// that evicts at the whole figure while its reservation covers a fraction of it
// outgrows the reservation under load.  The topology sizes each txn's board by
// this, and each txn sizes its cache by it, so the two agree.
u64 lib_x2prot::TxnCacheShare(u64 total_bytes, int ntxn) {
    return total_bytes / u64(i32_Max(ntxn, 1));
}

// Return the bytes of dedup windows that each of the NTXN txns of a node may
// hold, under a node dedup budget of DEDUPMB MB (10^6) and a node cache budget of
// RXCACHEMB MB.  A DEDUPMB of zero takes an eighth of RXCACHEMB: 768 MB a txn at
// the field defaults.  The topology adds this share to each txn's memory
// reservation, and each txn evicts its windows' keys at it, so the two agree.
// The share is at most 16 GB.  A txn sizes one hash for every key its share can
// hold (x2txn::DedupBudgetInit), and a hash of 2^29 buckets takes 4 GiB of
// bucket pointers, which the hash's u32 size wraps to zero.  At about a hundred
// bytes a key, 16 GB holds about 150M keys, so the hash stays at 2^28 buckets.
u64 lib_x2prot::TxnDedupShare(u32 dedupmb, u32 rxcachemb, int ntxn) {
    u64 node_bytes = dedupmb > 0 ? u64(dedupmb) * 1000000 : u64(u32_Max(rxcachemb, 1)) * 1000000 / 8;
    return u64_Min(TxnCacheShare(node_bytes, ntxn), u64(16000000000));
}

// Bytes of a node board of BOARD_BYTES that one of the NTXN txns maps for its
// readers, within a node cache of CACHE_BYTES.  The board divides between the
// txns as the cache does (TxnCacheShare), and a txn's board is at most its cache
// share, since the board holds the newest part of that cache.  The rest of the
// share is the txn's private board.
u64 lib_x2prot::TxnBoardShare(u64 board_bytes, u64 cache_bytes, int ntxn) {
    return u64_Min(TxnCacheShare(board_bytes, ntxn), TxnCacheShare(cache_bytes, ntxn));
}

// Size of a cache chunk, the block a record is cached in, for a deployment whose
// payload allowance is MAXPAYLOAD bytes: 128 KB, or the allowance plus room for
// the record's headers where larger, so a chunk holds the largest record admitted.
u32 lib_x2prot::CacheBlockSize(u32 maxpayload) {
    return u32_Max(131072, maxpayload + 1024);
}

// Return the partitions one txn handles when a node's TXNPERNODE txns spread the
// topology's NPART partitions between them.
u32 lib_x2prot::PartPerTxnN(i32 npart, i32 txnpernode) {
    u32 ntxn = u32(i32_Max(txnpernode, 1));
    return (u32(i32_Max(npart, 1)) + ntxn - 1) / ntxn;
}

// Return how many module processes of a node may write to one partition through
// its txn there, each holding up to a grant step of the partition's band unspent:
// GWPERNODE gateways, TXNPERNODE txns, CMTPERNODE committers, a supervisor and a
// monitor.  Userprocs write through the same band, and the topology does not
// bound their number, so they are not counted.
u32 lib_x2prot::PartWriterN(i32 gwpernode, i32 txnpernode, i32 cmtpernode) {
    i32 nproc = i32_Max(gwpernode, 0) + i32_Max(txnpernode, 0) + i32_Max(cmtpernode, 0) + 2;
    return u32(nproc);
}

// Return the bytes a writer's grant runs ahead of its charged offset, for cache
// chunks of CHUNK_SIZE bytes: two chunks, the smallest lead that keeps a writer
// at full rate while its next grant is on the way.
u32 lib_x2prot::GrantStepBytes(u32 chunk_size) {
    return 2 * chunk_size;
}

// Return the bytes of control-plane publishes a writer sends together: 8 KB, a few requests to
// /sys/req with their answer bounds.  A control grant runs this far past what the writer holds
// queued, and a writer holds a queued burst up to this size until its credit covers all of it, so
// requests a client sends together ride one publish and reach /sys/cmd in one record.
u32 lib_x2prot::GrantBurstBytes() {
    return 8192;
}

// Return the bytes of one partition band at a txn whose boards hold NCHUNK chunks
// of CHUNK_SIZE bytes and which handles NPART partitions: what the pairs of one
// partition may hold together in one protect class.
// The txn reserves half its chunks for its protect classes.  Each partition takes
// two bands, one for its pairs' records and one for its gf read, plus one spare
// band, which lets a partition this txn takes on draw a band while a moved
// partition keeps its own until its records leave.  A protect class fills one
// chunk at a time, so the chunks a class fills hold at least half their bytes and
// the class leaves one chunk open.  So 2 * NPART + 1 bands of the size returned
// fit the reserved chunks.
u64 lib_x2prot::BandBytes(u64 nchunk, u32 chunk_size, u32 npart) {
    u64 nband = 2 * u64(npart) + 1;
    return algo::u64_SubClip(nchunk / 2, nband) * u64(chunk_size) / 2 / nband;
}

// Return the bytes of a partition band of BAND bytes that its data never spends: the control
// reserve, an eighth of the band and at least one chunk of CHUNK_SIZE bytes.  A control writer's
// grant waits until its lead reaches a chunk (x2txn::GrantStarvedQ), and a band held by stuck
// data frees nothing, so a reserve below a chunk would starve the operator's command.
u64 lib_x2prot::BandReserveBytes(u64 band, u32 chunk_size) {
    return u64_Max(band / 8, u64(chunk_size));
}

// Return the bytes of a partition band of BAND bytes that only root's control-plane traffic
// spends: the root slice of the control reserve (BandReserveBytes), a quarter of the reserve and
// at least one chunk of CHUNK_SIZE bytes, never more than the reserve.  Non-root control traffic
// stops a root slice short of the band, so while a storage hold frees nothing, standing sessions
// spend the rest of the reserve and root's command still finds a chunk of lead
// (x2txn::GrantStarvedQ).
u64 lib_x2prot::RootReserveBytes(u64 band, u32 chunk_size) {
    u64 reserve = lib_x2prot::BandReserveBytes(band, chunk_size);
    return u64_Min(reserve, u64_Max(reserve / 4, u64(chunk_size)));
}

// Return how many chunks the readers' lanes of a txn may pin together, of NCHUNK
// chunks its boards hold, when its protect classes may hold up to NPROTECT chunks
// and its reserve class up to NRESERVE: what is left past both, less one.
// A reader that stops pins every chunk its lane references.  Stopped committers
// whose partitions keep sequencing pin chunks the live class can no longer evict,
// and a protect class then finds none for a record the txn promised to save.  The
// chunks left past the protect classes, the reserve and the pins are what a
// protect class takes from, and the one chunk kept back makes that at least one.
// A reference past the count goes by copy.
u64 lib_x2prot::PinCapN(u64 nchunk, u64 nprotect, u64 nreserve) {
    return algo::u64_SubClip(nchunk, nprotect + nreserve + 1);
}

// Return why ATTR of topology ROW lies outside its floor MIN or its ceiling MAX,
// naming the bound, or an empty string when it lies inside.  A zero MAX is no
// ceiling.  The value is judged as the field holds it; its reader refuses a decimal value
// outside the field's type.  topo
// -update and x2topo -check both refuse through this, so a generated topology
// could also be moved to live.
tempstr lib_x2prot::CheckTopoattrBound(x2db::Topo &row, algo::strptr attr, u64 min, u64 max) {
    tempstr ret;
    algo::Tuple tuple;
    algo::Tuple_ReadStrptr(tuple, tempstr() << row, false);
    i64 value = 0;
    i64_ReadStrptrMaybe(value, algo::attr_GetString(tuple, attr));
    if (value < i64(min)) {
        ret << "below the attribute's floor"
            << Keyval("attr", attr)
            << Keyval("value", value)
            << Keyval("floor", min);
    } else if (max > 0 && value > i64(max)) {
        ret << "above the attribute's ceiling"
            << Keyval("attr", attr)
            << Keyval("value", value)
            << Keyval("ceiling", max);
    }
    return ret;
}

// Return why two attributes of topology ROW cannot stand together, or an empty
// string when they can.  topo -update and x2topo -check both refuse through this.
// A Kafka consumer-protocol member heartbeats every kafkahbms and is removed
// after kafkasessionms of silence, so an interval at or past the session timeout
// would time every member out between heartbeats.  The size budget against the
// segment size is checked the same way (CheckRetmb).  The heartbeat ceiling
// maxhbtimeout is not judged: it shortens the session, and the interval follows
// the session (KafkaHbMs).
// A txn holds a band of protected bytes for every partition it handles, and the
// partition's sources draw grants of a step from it (BandBytes, GrantStepBytes).
// A writer keeps a step unspent while idle, so the band must hold a step for each
// module writer of the node (PartWriterN) plus the largest record, a cache chunk,
// past the control reserve, which data never spends (BandReserveBytes).  A band of
// NEED * 8/7 bytes, and of NEED plus a chunk, holds both.  The refusal names the
// rxcachemb that fits.  Idle userprocs each keep a step
// from what the band holds past that, so a minimum cache leaves them little.  A
// partition count past the partition axis of a stream id is refused first.
tempstr lib_x2prot::CheckTopoRelation(x2db::Topo &row) {
    tempstr ret;
    x2::StreamId partaxis;
    i32 maxpart = part_Get(partaxis);
    u32 chunk = lib_x2prot::CacheBlockSize(row.maxpayload);
    u32 npart = lib_x2prot::PartPerTxnN(row.npart, row.txnpernode);
    u64 nwriter = lib_x2prot::PartWriterN(row.gwpernode, row.txnpernode, row.cmtpernode);
    u64 share = lib_x2prot::TxnCacheShare(u64(u32_Max(row.rxcachemb, 1)) * 1000000, row.txnpernode);
    u64 band = lib_x2prot::BandBytes(share / chunk, chunk, npart);
    u64 nband = 2 * u64(npart) + 1;
    u64 need = nwriter * lib_x2prot::GrantStepBytes(chunk) + chunk;
    u64 needband = u64_Max((need * 8 + 6) / 7, need + chunk);
    u64 minshare = 2 * nband * (2 * needband + chunk) + 2 * nband * chunk;
    tempstr retmb = CheckRetmb(row.retmb, row.cmtsegmb);
    if (row.npart > maxpart) {
        ret << "npart is past what the partition axis names"
            << Keyval("npart", row.npart)
            << Keyval("maxpart", maxpart);
    } else if (i64(row.kafkahbms) >= i64(row.kafkasessionms)) {
        ret << "kafkahbms has to be below kafkasessionms"
            << Keyval("kafkahbms", row.kafkahbms)
            << Keyval("kafkasessionms", row.kafkasessionms);
    } else if (ch_N(retmb)) {
        ret << retmb;
    } else if (band - u64_Min(band, lib_x2prot::BandReserveBytes(band, chunk)) < need) {
        ret << "rxcachemb leaves a partition band, past its control reserve, smaller than a grant step for each module writer and a chunk"
            << Keyval("band", band)
            << Keyval("nwriter", nwriter)
            << Keyval("chunk", chunk)
            << Keyval("min_rxcachemb", (minshare * u64(i32_Max(row.txnpernode, 1)) + 999999) / 1000000);
    }
    return ret;
}

// Return why a size budget of RETMB MB cannot stand beside commit segments of
// CMTSEGMB MB, or an empty string when it can.  Retention drops whole segments
// and never the active one, so a store that holds fewer than four segments cannot
// rotate, and a store with no segment size has nothing to drop.  A RETMB of 0 is
// no budget and always passes.  x2topo -check, topo -update and part -update all
// refuse through this.
tempstr lib_x2prot::CheckRetmb(u32 retmb, i32 cmtsegmb) {
    tempstr ret;
    if (retmb == 0) {
        // no size budget
    } else if (cmtsegmb <= 0) {
        ret << "retmb is set but cmtsegmb is zero: the store has no retirement unit";
    } else if (u64(retmb) < 4 * u64(cmtsegmb)) {
        ret << "store holds fewer than 4 segments: retention cannot rotate"
            << Keyval("retmb", retmb)
            << Keyval("cmtsegmb", cmtsegmb);
    }
    return ret;
}

// The session timeout, ms, a gateway arms for a consumer-protocol member of
// topology ROW: kafkasessionms, clamped to the heartbeat ceiling maxhbtimeout
// (seconds) when set.
i64 lib_x2prot::KafkaSessionMs(x2db::Topo &row) {
    i64 ms = i64(row.kafkasessionms);
    i64 maxms = i64(row.maxhbtimeout) * 1000;
    return maxms > 0 && ms > maxms ? maxms : ms;
}

// The interval, ms, a gateway tells a consumer-protocol member of topology ROW to
// heartbeat at: kafkahbms, bounded to a third of the session timeout
// (KafkaSessionMs), so a member has two heartbeats to miss before it times out.
i64 lib_x2prot::KafkaHbMs(x2db::Topo &row) {
    i64 ms = i64(row.kafkahbms);
    i64 bound = KafkaSessionMs(row) / 3;
    return bound > 0 && ms > bound ? bound : ms;
}

// TRUE when CFG is the index NAME over the stream STREAM_ID.  A name is unique
// among one stream's indexes, so an index is identified as <path>:<name>; two
// streams may each hold an index of the same name.
bool lib_x2prot::IndexNamedQ(const x2::Index &cfg, x2::StreamId stream_id, algo::strptr name) {
    return cfg.stream_id == stream_id && strptr(cfg.index) == name;
}

// TRUE when NAME can be the name of a multires index: not empty, no slash, and no
// leading dot.  A resolution's store is the directory res.<stream>.<name> under
// the declaring store, and the waiter removes it when the stream is forgotten, so
// a name with a slash or a dot component would reach another directory.  The
// index command and the store both ask this one rule.
bool lib_x2prot::ResolutionNameQ(algo::strptr name) {
    return ch_N(name) > 0 && name.elems[0] != '.' && algo::FindChar(name, '/') < 0;
}

// TRUE when FLD is a field of the index CFG: the same stream and the same index.
bool lib_x2prot::IndexfldOfQ(const x2::Indexfld &fld, const x2::Index &cfg) {
    return fld.stream_id == cfg.stream_id && strptr(fld.index) == strptr(cfg.index);
}

// Copy into CFG the fields MSG declares: the index's name, stream, keyspace and
// type.  CFG's defrag and bufsize stay, since they arrive on x2.IndexDefragMsg,
// and the key fields arrive on x2.IndexFldMsg.
void lib_x2prot::CopyIndexDecl(x2::Index &cfg, const x2::IndexMsg &msg) {
    cfg.index = msg.index;
    cfg.stream_id = msg.stream_id;
    cfg.keyspace = msg.keyspace;
    cfg.builtin = msg.builtin;
    cfg.indextype = msg.indextype;
    cfg.keylen = msg.keylen;
    cfg.history = msg.history;
    cfg.period = msg.period;
    cfg.nbar = msg.nbar;
    cfg.max_age = msg.max_age;
}

// Copy into MSG the fields of CFG that x2.IndexMsg declares, the inverse of
// CopyIndexDecl.
void lib_x2prot::CopyIndexMsg(x2::IndexMsg &msg, const x2::Index &cfg) {
    msg.index = cfg.index;
    msg.stream_id = cfg.stream_id;
    msg.keyspace = cfg.keyspace;
    msg.builtin = cfg.builtin;
    msg.indextype = cfg.indextype;
    msg.keylen = cfg.keylen;
    msg.history = cfg.history;
    msg.period = cfg.period;
    msg.nbar = cfg.nbar;
    msg.max_age = cfg.max_age;
}

// Copy into FLD the index field MSG adds.
void lib_x2prot::CopyIndexfld(x2::Indexfld &fld, const x2::IndexFldMsg &msg) {
    fld.index = msg.index;
    fld.stream_id = msg.stream_id;
    fld.msgfield = msg.msgfield;
    fld.msgtype = msg.msgtype;
    fld.fldtype = msg.fldtype;
    fld.arg = msg.arg;
    fld.offset = msg.offset;
    fld.width = msg.width;
    fld.aux = msg.aux;
}

// Copy into MSG the index field FLD, the inverse of CopyIndexfld.
void lib_x2prot::CopyIndexFldMsg(x2::IndexFldMsg &msg, const x2::Indexfld &fld) {
    msg.index = fld.index;
    msg.stream_id = fld.stream_id;
    msg.msgfield = fld.msgfield;
    msg.msgtype = fld.msgtype;
    msg.fldtype = fld.fldtype;
    msg.arg = fld.arg;
    msg.offset = fld.offset;
    msg.width = fld.width;
    msg.aux = fld.aux;
}

// Read the u32 at byte OFF of MSG into VAL, and return whether it lies inside the
// message.  An end field amc adds for a varlen is such a u32, an offset into the
// varlen area.
static bool ReadEndfldMaybe(ams::MsgHeader &msg, i32 off, u32 &val) {
    bool ret = off >= 0 && u64(off) + 4 <= u64(msg.length);
    if (ret) {
        memcpy(&val, (u8*)&msg + off, 4);
    }
    return ret;
}

// Write to KEY the bytes of the field FLD in MSG, and return whether MSG is of the
// field's type and holds it.  The field's layout (algo.Fldtype) says where the
// bytes are: an inline array or string at its offset, a varlen between the end
// fields amc adds, or a computed field, which a reader knows by name.  An
// unsigned integer field is its value as eight bytes, most significant first
// (IdKeyAppend), so its keys sort by number.  Every bound comes off the wire, so a
// field reaching past the message is refused and KEY is empty, whatever offset
// and width the field claims.
bool lib_x2prot::IndexfldKeyMaybe(const x2::Indexfld &fld, ams::MsgHeader &msg, algo::cstring &key) {
    bool ret = msg.type == fld.msgtype;
    ch_RemoveAll(key);
    u8 *base = (u8*)&msg;
    i64 beg = fld.offset;
    i64 end = i64(fld.offset) + fld.width;
    bool computed = fld.fldtype == algo_Fldtype_cppfunc || lib_x2prot::IndexfldIntQ(fld);
    // an inline field must lie whole inside the message before any byte is read,
    // since a client registered its layout
    bool inside = beg >= 0 && fld.width >= 0 && end <= i64(msg.length);
    u64 id = 0;
    if (!ret) {
        // another message type
    } else if (lib_x2prot::IndexfldIntQ(fld)) {
        ret = lib_x2prot::IndexfldIdMaybe(fld, msg, id);
        if (ret) {
            lib_x2prot::IdKeyAppend(key, id);
        }
    } else if (fld.fldtype == algo_Fldtype_cppfunc) {
        x2::SsimMsg *ssimmsg = strptr(fld.msgfield) == "x2.SsimMsg/pkey" ? x2::SsimMsg_Castdown(msg) : NULL;
        ret = ssimmsg != NULL;
        if (ssimmsg) {
            key << x2::pkey_Get(*ssimmsg);
        }
    } else if (fld.fldtype == algo_Fldtype_varlen || fld.fldtype == algo_Fldtype_varlen2) {
        u32 begoff = 0;
        u32 endoff = 0;
        ret = fld.width == 0 || ReadEndfldMaybe(msg, fld.width, begoff);
        ret = ret && (fld.fldtype == algo_Fldtype_varlen || ReadEndfldMaybe(msg, fld.aux, endoff));
        beg = i64(fld.offset) + begoff;
        end = fld.fldtype == algo_Fldtype_varlen ? i64(msg.length) : i64(fld.offset) + endoff;
    } else if (fld.fldtype == algo_Fldtype_rpascal) {
        ret = fld.width > 0 && inside;
        end = ret ? beg + i64_Min(base[end - 1], fld.width - 1) : beg;
    } else if (fld.fldtype == algo_Fldtype_rightpad) {
        ret = inside;
        while (ret && end > beg && base[end - 1] == u8(fld.aux)) {
            end--;
        }
    } else if (fld.fldtype == algo_Fldtype_leftpad) {
        ret = inside;
        while (ret && beg < end && base[beg] == u8(fld.aux)) {
            beg++;
        }
    } else {
        // a fixed array of char reads to its first NUL
        ret = fld.fldtype == algo_Fldtype_fixed && strptr(fld.arg) == "char" && inside;
        algo::strptr bytes = ret ? algo::strptr((char*)base + beg, i32(end - beg)) : algo::strptr();
        i32 nul = algo::FindChar(bytes, '\0');
        end = nul >= 0 ? beg + nul : end;
    }
    bool span = computed || (beg >= 0 && beg <= end && end <= i64(msg.length));
    ret = ret && span;
    if (ret && !computed) {
        key << algo::strptr((char*)base + beg, i32(end - beg));
    }
    return ret;
}

// TRUE when an index whose keys are at most KEYLEN bytes wide cuts KEY: KEY is
// longer than KEYLEN, so the index holds its first KEYLEN bytes, shared with every
// key that begins the same way.  An index of width 0 holds every key whole.
bool lib_x2prot::KeyCutQ(algo::strptr key, u32 keylen) {
    return keylen > 0 && u32(key.n_elems) > keylen;
}

// Return the key that an index whose keys are at most KEYLEN bytes wide holds KEY
// under: KEY whole when it fits or KEYLEN is 0, else its first KEYLEN bytes.  A
// read of KEY is authorized at that key.
algo::strptr lib_x2prot::KeyCut(algo::strptr key, u32 keylen) {
    return KeyCutQ(key, keylen) ? algo::strptr(key.elems, i32(keylen)) : key;
}

// Append to OUT the key an index keeps the unsigned integer ID under: its eight
// bytes, most significant first, so the keys sort by number.
void lib_x2prot::IdKeyAppend(algo::cstring &out, u64 id) {
    for (int i = 7; i >= 0; i--) {
        ch_Alloc(out) = char(u8(id >> (i * 8)));
    }
}

// Set ID to the unsigned integer KEY holds, a key IdKeyAppend wrote, and return
// whether KEY is eight bytes long.
bool lib_x2prot::IdKeyMaybe(algo::strptr key, u64 &id) {
    bool ret = key.n_elems == 8;
    if (ret) {
        u64 val = 0;
        for (int i = 0; i < 8; i++) {
            val = (val << 8) | u8(key.elems[i]);
        }
        id = val;
    }
    return ret;
}

// Set ID to the id that KEY, a reader's key of a dense index, names, and return
// whether KEY is that id in decimal: digits alone, no leading zero but in 0
// itself, at most 2^64-1.  One id then has one key, so the gateway judges a grant
// at the same key whose id the store reads.
bool lib_x2prot::DecimalIdMaybe(algo::strptr key, u64 &id) {
    bool ret = ch_N(key) > 0 && ch_N(key) <= 20 && (key.elems[0] != '0' || ch_N(key) == 1);
    u64 val = 0;
    for (int i = 0; ret && i < ch_N(key); i++) {
        u8 digit = u8(key.elems[i] - '0');
        ret = digit <= 9 && val <= (~u64(0) - digit) / 10;
        val = ret ? val * 10 + digit : val;
    }
    if (ret) {
        id = val;
    }
    return ret;
}

// Set ID to the unsigned integer the field FLD holds in MSG, and return whether
// MSG is of the field's type and holds it.  A fixed_be field reads big-endian and
// every other one natively.  A field reaching past the message is refused, since
// its offset came off a control record.
bool lib_x2prot::IndexfldIdMaybe(const x2::Indexfld &fld, ams::MsgHeader &msg, u64 &id) {
    bool ret = msg.type == fld.msgtype && lib_x2prot::IndexfldIntQ(fld)
        && fld.offset >= 0 && u64(fld.offset) + u64(fld.width) <= u64(msg.length);
    if (ret) {
        u8 *at = (u8*)&msg + fld.offset;
        u64 val = 0;
        if (fld.fldtype == algo_Fldtype_fixed_be) {
            frep_(i, fld.width) {
                val = (val << 8) | at[i];
            }
        } else {
            memcpy(&val, at, fld.width);
        }
        id = val;
    }
    return ret;
}

// Return x2.KeyedMsg/key as a field of the index NAME over STREAM_ID: the key a
// keyed message carries, ahead of its payload.  The layout comes from the
// compiled-in struct, and gendb.msgfield publishes the same row (atf_unit
// lib_x2prot.KeyedIndexfld holds the two equal).
x2::Indexfld lib_x2prot::GetKeyedMsgKeyfld(x2::StreamId stream_id, algo::strptr name) {
    x2::Indexfld ret;
    ret.index = name;
    ret.stream_id = stream_id;
    ret.msgfield = "x2.KeyedMsg/key";
    ret.msgtype = ams_MsgHeader_type_x2_KeyedMsg;
    ret.fldtype = algo::Fldtype(algo_Fldtype_varlen2);
    ret.arg = "char";
    ret.offset = ssizeof(x2::KeyedMsg);
    ret.width = 0;
    ret.aux = i32(offsetof(x2::KeyedMsg, key_end));
    return ret;
}

// Return x2.MetricBlockMsg/metric as a field of the index NAME over STREAM_ID:
// the metric a block of bars belongs to.  The layout comes from the compiled-in
// struct, and gendb.msgfield publishes the same row.
x2::Indexfld lib_x2prot::GetMetricBlockKeyfld(x2::StreamId stream_id, algo::strptr name) {
    x2::Indexfld ret;
    ret.index = name;
    ret.stream_id = stream_id;
    ret.msgfield = "x2.MetricBlockMsg/metric";
    ret.msgtype = ams_MsgHeader_type_x2_MetricBlockMsg;
    ret.fldtype = algo::Fldtype(algo_Fldtype_varlen2);
    ret.arg = "char";
    ret.offset = ssizeof(x2::MetricBlockMsg);
    ret.width = 0;
    ret.aux = i32(offsetof(x2::MetricBlockMsg, metric_end));
    return ret;
}

// Return x2.SsimMsg/pkey as a field of the index NAME over STREAM_ID: the key of
// the ssim row a message carries, which x2::pkey_Get computes.
x2::Indexfld lib_x2prot::GetSsimMsgPkeyfld(x2::StreamId stream_id, algo::strptr name) {
    x2::Indexfld ret;
    ret.index = name;
    ret.stream_id = stream_id;
    ret.msgfield = "x2.SsimMsg/pkey";
    ret.msgtype = ams_MsgHeader_type_x2_SsimMsg;
    ret.fldtype = algo::Fldtype(algo_Fldtype_cppfunc);
    ret.arg = "algo.cstring";
    return ret;
}

// TRUE when FLD reads a string of bytes, which a sparse index takes as a key: an
// inline array or string of char, a varlen of char or u8, or a computed field a
// reader of x2 knows (x2.SsimMsg/pkey).
bool lib_x2prot::IndexfldBytesQ(const x2::Indexfld &fld) {
    bool chararg = strptr(fld.arg) == "char";
    bool varlen = fld.fldtype == algo_Fldtype_varlen || fld.fldtype == algo_Fldtype_varlen2;
    bool layout = varlen || fld.fldtype == algo_Fldtype_fixed || fld.fldtype == algo_Fldtype_rpascal
        || fld.fldtype == algo_Fldtype_rightpad || fld.fldtype == algo_Fldtype_leftpad;
    bool computed = fld.fldtype == algo_Fldtype_cppfunc && strptr(fld.msgfield) == "x2.SsimMsg/pkey";
    return (chararg && layout) || (strptr(fld.arg) == "u8" && varlen) || computed;
}

// TRUE when FLD reads an unsigned integer, which a dense index takes as an id.
bool lib_x2prot::IndexfldIntQ(const x2::Indexfld &fld) {
    bool fixed = fld.fldtype == algo_Fldtype_fixed || fld.fldtype == algo_Fldtype_fixed_be;
    algo::strptr arg = fld.arg;
    return fixed && (arg == "u8" || arg == "u16" || arg == "u32" || arg == "u64") && fld.width >= 1 && fld.width <= 8;
}

// -----------------------------------------------------------------------------

// Return true when LINE is a stderr line that the gateway writes when a command gave no answer
// within CmdDeadline (x2gw::Cmdreq_Answer, Cmdreq_Timeout): every such line starts "timed out: ".
// A refusal and a node recorded down answer in other words, so a client tells a slow command
// from a refused one here.
bool lib_x2prot::CmdTimedOutQ(algo::strptr line) {
    return algo::StartsWithQ(line, "timed out: ");
}

// The gateway's answer deadline, in seconds: how long x2gw gives a command, and an
// acked publish, before it answers Request_timeout.  It is 10s in a release run,
// and any positive X2CMDDEADLINE replaces it, so an instrumented run several times
// slower waits longer.  The gateway enforces it and a client waiting on an answer
// bounds its wait by it, so both read it here.
double lib_x2prot::CmdDeadline() {
    double ret = 10.0;
    if (char *deadline_z = getenv(algo_lib::dev_envvar_X2CMDDEADLINE)) {
        double deadline = 0;
        strptr deadline_str = strptr(deadline_z);
        algo::StringIter iter(deadline_str);
        if (algo::TryParseDouble(iter, deadline) && deadline > 0) {
            ret = deadline;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the node name NODE stands for: node-2 for the index 2, and NODE as given
// otherwise, a name (node-2) or a key (dev2.node-2).
tempstr lib_x2prot::NodeName(algo::strptr node) {
    i32 nodeidx = -1;
    tempstr ret;
    if (i32_ReadStrptrMaybe(nodeidx, node)) {
        ret << "node-" << nodeidx;
    } else {
        ret << node;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Overwrite in read request MSG what a userproc's lane may not state, when LANE_PROC_ID, the proc
// that writes the lane MSG arrived on, is a userproc; a module's message is untouched.  The proc
// ids become the lane writer's, so a cursor, its cancel and its delivery are the child's own.  The
// role becomes read, the one role a reader holds, so the child never poses as a committer.  The
// stream end is cleared, because the txn notes the end a request carries, and an end comes only
// from the stream's appender: a txn that does not know a closed child's end asks the appender
// for it (x2txn::EndAsk).
// The child still maps the slot after a reader takes the message, so the stamp holds only
// because MSG is the reader's private copy (lib_ams::CopyIn).
void lib_x2prot::UserprocReadreqStamp(ams::ProcId lane_proc_id, x2::ReadreqMsg &msg) {
    if (ams::proctype_Get(lane_proc_id) == ams_Proctype_user) {
        msg.request_id.proc_id = lane_proc_id;
        msg.member_id.proc_id = lane_proc_id;
        msg.member_id.role = x2::MemberRole(x2_MemberRole_read);
        msg.eof = 0;
    }
}
