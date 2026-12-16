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
#include "include/gen/x2rest_gen.h"
#include "include/gen/x2rest_gen.inl.h"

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

// Return the cache budget a node runs with, in MB: MB, a budget the topology states, at
// PCT percent (topo cachepct, the share of the stated budgets that x2topo found the hosts
// hold), floored at 1.  A budget of zero or less keeps its meaning (off, or derived from
// another budget), so the cut returns it as it is.
i64 lib_x2prot::CutMb(i64 mb, u32 pct) {
    return mb > 0 ? i64_Max(1, mb * i64(pct) / 100) : mb;
}

// Return the cache budget of a node's txns in MB: RXCACHEMB, the topology's stated
// rxcachemb, floored at 1 and cut to PCT percent (topo cachepct).
u32 lib_x2prot::RxcacheMb(u32 rxcachemb, u32 pct) {
    return u32(CutMb(u32_Max(rxcachemb, 1), pct));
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

// Return the largest message the segment of GRP carries in topology TOPO.  A lane that carries
// a record (txnall, txnpr, and prtxn's data lane) takes the payload allowance, a board a cache
// block, and every other lane 4096, one frame.  The lanes follow the topology a process boots
// with, so a change of maxpayload reaches them at the next full restart.
u32 lib_x2prot::ShmMaxmsg(x2db::Topo &topo, ams::GrpId grp) {
    bool netlane = grp.grptype == ams_Grptype_txnall || grp.grptype == ams_Grptype_txnpr;
    bool publane = grp.grptype == ams_Grptype_prtxn && grp.index % ams_Trafficclass_value_Enum_N == ams_Trafficclass_value_data;
    u32 ret = 4096;
    if (grp.grptype == ams_Grptype_board) {
        ret = CacheBlockSize(topo.maxpayload);
    } else if (netlane || publane) {
        ret = u32_Max(4096, topo.maxpayload);
    }
    return ret;
}

// Return the body of the segment of GRP in topology TOPO, before the ring or board geometry
// (lib_ams::ShmSize, lib_ams::BoardSize) adds its header and overflow.  A board is the txn's
// share of boardmb, at most its share of rxcachemb.  A loopback topology is one machine, so a
// ring absorbs less and a quarter suffices.
u64 lib_x2prot::ShmBody(x2db::Topo &topo, ams::GrpId grp) {
    u64 ret = 1 << 20;
    if (grp.grptype == ams_Grptype_txnall) {
        ret = 1 << 24;// from network, shared
    } else if (grp.grptype == ams_Grptype_txnctl) {
        ret = 1 << 17;// the txn's control to one process: small, bounded, unicast
    } else if (grp.grptype == ams_Grptype_mongw || grp.grptype == ams_Grptype_cmtdev || grp.grptype == ams_Grptype_devcmt) {
        ret = 1 << 16;// small bounded requests and answers, or a per-gateway metric feed
    } else if (grp.grptype == ams_Grptype_lstdev || grp.grptype == ams_Grptype_devlst) {
        ret = 1 << 18;// store requests and answers; reads and writes stay in the committer
    } else if (grp.grptype == ams_Grptype_prtxn && grp.index % ams_Trafficclass_value_Enum_N == ams_Trafficclass_value_gapfill) {
        ret = 1 << 18;// the control lane toward a txn carries the member heartbeats
    } else if (grp.grptype == ams_Grptype_board) {
        ret = TxnBoardShare(u64(topo.boardmb) * 1000000, u64(RxcacheMb(topo.rxcachemb, topo.cachepct)) * 1000000, topo.txnpernode);
    }
    if (grp.grptype != ams_Grptype_board && topo.nettype == x2db_Nettype_nettype_loop) {
        ret /= 4;
    }
    return ret;
}

// Return the most partitions one txn of a node starts as handler of, when the topology deals
// NPART partitions of a cluster of NSUP nodes to TXNPERNODE txns by PartTxnIdx.  Every node
// deals each partition to the same txn index: the block of NSUP partitions b*NSUP .. b*NSUP+NSUP-1
// goes to txn b mod TXNPERNODE.  Txn 0 takes block 0, so it handles the most: whole blocks 0,
// TXNPERNODE, 2*TXNPERNODE and so on, and the partial last block when its index falls to txn 0.
// With NPART <= NSUP txn 0 handles every partition, more than NPART / TXNPERNODE.  At least 1.
// A txn cuts its cache share into 2 * PartPerTxnN + 1 bands (BandBytes), so where the deal is
// uneven every txn's band is smaller than an even split of NPART would give: with NPART <= NSUP,
// by about TXNPERNODE (9 partitions, 9 nodes, 2 txns: 19 bands, not 11), and txns 1 and up
// handle no partition yet keep their share.
u32 lib_x2prot::PartPerTxnN(i32 npart, i32 nsup, i32 txnpernode) {
    u32 ntxn = u32(i32_Max(txnpernode, 1));
    u32 nblock = u32(i32_Max(nsup, 1));
    u32 nfull = u32(i32_Max(npart, 0)) / nblock;
    u32 rem = u32(i32_Max(npart, 0)) % nblock;
    u32 ret = (nfull + ntxn - 1) / ntxn * nblock + (nfull % ntxn == 0 ? rem : 0);
    return u32_Max(ret, 1);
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

// Return the bytes a writer's grant runs ahead of its charged offset: 256 KB, the
// smallest lead that keeps a writer at full rate while its next grant is on the
// way.  The payload allowance leaves it alone: a data grant also covers the head of
// the writer's queue (x2txn::GrantWantN), so one record past a step still goes, and
// a larger allowance queues no more bytes.
u32 lib_x2prot::GrantStepBytes() {
    return 262144;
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
// Return the bytes of one partition band at a txn of topology ROW, as the topology sizes the
// txn's cache: its share of rxcachemb at cachepct (RxcacheMb) in chunks of the cache block
// size (BandBytes).  A txn computes its own band from the board it maps (x2txn::BandBytes);
// a process with no board, such as a monitor, reads this one.
u64 lib_x2prot::TopoBandBytes(x2db::Topo &row) {
    return lib_x2prot::TopoBandBytes(row.maxpayload, row.npart, row.nsup, row.txnpernode, RxcacheMb(row.rxcachemb, row.cachepct));
}

// Return the bytes of one partition band at a txn of a topology of MAXPAYLOAD, NPART, NSUP,
// TXNPERNODE and RXCACHEMB, the cache budget the txns run with (RxcacheMb), for a caller that holds
// them in a record of its own (lib_x2::TopoBandBytes).
u64 lib_x2prot::TopoBandBytes(u32 maxpayload, i32 npart, i32 nsup, i32 txnpernode, u32 rxcachemb) {
    u32 chunk = lib_x2prot::CacheBlockSize(maxpayload);
    u32 partpertxn = lib_x2prot::PartPerTxnN(npart, nsup, txnpernode);
    u64 share = lib_x2prot::TxnCacheShare(u64(u32_Max(rxcachemb, 1)) * 1000000, txnpernode);
    return lib_x2prot::BandBytes(share / chunk, chunk, partpertxn);
}

// A txn holds a band of protected bytes for every partition it handles, and the
// partition's sources draw grants of a step from it (BandBytes, GrantStepBytes).
// A writer keeps a step unspent while idle, so the band must hold a step for each
// module writer of the node (PartWriterN) plus the largest record, a cache chunk,
// past the control reserve, which data never spends (BandReserveBytes).  A band of
// NEED * 8/7 bytes, and of NEED plus a chunk, holds both.  Return why ROW's band
// is too small, naming the stated rxcachemb that fits at the row's cachepct, or an
// empty string.  Idle userprocs each keep a step from what the band holds past
// that, so a minimum cache leaves them little.  CheckTopoRelation and x2topo's
// DeriveCache both judge the band through this.
tempstr lib_x2prot::CheckBand(x2db::Topo &row) {
    tempstr ret;
    u32 chunk = lib_x2prot::CacheBlockSize(row.maxpayload);
    u32 npart = lib_x2prot::PartPerTxnN(row.npart, row.nsup, row.txnpernode);
    u64 nwriter = lib_x2prot::PartWriterN(row.gwpernode, row.txnpernode, row.cmtpernode);
    u64 band = lib_x2prot::TopoBandBytes(row);
    u64 nband = 2 * u64(npart) + 1;
    u64 need = nwriter * u64_Max(lib_x2prot::GrantStepBytes(), chunk) + chunk;
    u64 needband = u64_Max((need * 8 + 6) / 7, need + chunk);
    u64 minshare = 2 * nband * (2 * needband + chunk) + 2 * nband * chunk;
    u64 min_cutmb = (minshare * u64(i32_Max(row.txnpernode, 1)) + 999999) / 1000000;
    u64 pct = u32_Max(row.cachepct, 1);
    if (band - u64_Min(band, lib_x2prot::BandReserveBytes(band, chunk)) < need) {
        ret << "rxcachemb leaves a partition band, past its control reserve, smaller than a grant step for each module writer and a chunk"
            << Keyval("band", band)
            << Keyval("nwriter", nwriter)
            << Keyval("chunk", chunk)
            << Keyval("cachepct", row.cachepct)
            << Keyval("min_rxcachemb", (min_cutmb * 100 + pct - 1) / pct);
    }
    return ret;
}

// Return why ROW's fields cannot stand together, or an empty string.  A partition
// count past the partition axis of a stream id is refused first, the band last.
tempstr lib_x2prot::CheckTopoRelation(x2db::Topo &row) {
    tempstr ret;
    x2::StreamId partaxis;
    i32 maxpart = part_Get(partaxis);
    tempstr retmb = CheckRetmb(row.retmb, row.cmtsegmb);
    tempstr band = CheckBand(row);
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
    } else if (ch_N(band)) {
        ret << band;
    }
    return ret;
}

// Return the partition stores one node holds when the topology's NPART partitions of NCMT
// copies spread evenly over NSUP nodes: one store of partition 0 on every node, and the copies
// of the others shared out.  A copy count past the node count counts each node once.
u32 lib_x2prot::NodeStoreN(i32 npart, i32 ncmt, i32 nsup) {
    u64 nnode = u64(i32_Max(nsup, 1));
    u64 ncopy = u64_Min(u64(i32_Max(ncmt, 1)), nnode);
    u64 nother = u64(i32_Max(npart - 1, 0));
    return u32(1 + (nother * ncopy + nnode - 1) / nnode);
}

// Return the largest retmb whose stores fit LIMITMB MB of a volume holding PERVOL stores of
// ROW's other sizes (CheckRetainFit), 0 when none does.
static u64 MaxRetmb(x2db::Topo &row, u64 pervol, u64 limitmb) {
    u64 fixed = u64(row.cmtfloormb) + u64(i32_Max(row.cmtsegmb, 0)) + u64(row.maxholdmb);
    u64 room = algo::u64_SubClip(limitmb / u64_Max(pervol, 1), fixed);
    return row.maxholdmb ? room : room / 2;
}

// Return why the retention of ROW does not fit a node of NVOL store volumes, the smallest of
// MAXGB GB, or an empty string.  A committer places stores on its volumes in turn and reads no
// free space, so a volume takes its share of the node's stores (NodeStoreN), and each store
// grows to retmb, plus a principal's cuts (maxholdmb, 0 = retmb), plus the bytes a lagging copy
// holds back (cmtfloormb), plus the open segment (cmtsegmb).  That sum stays within 80% of the
// volume, below space_low, so a cluster under steady load raises no space alarm.  retmb 0 keeps
// every record and fills a volume of any size, so it is refused once a volume states a size.
// A MAXGB of 0 is a volume of unknown size and an NVOL of 0 a node with no store; both pass.
// x2topo -check, topo -update and part -create refuse through this.
tempstr lib_x2prot::CheckRetainFit(x2db::Topo &row, u32 nvol, u32 maxgb) {
    tempstr ret;
    u64 nstore = NodeStoreN(row.npart, row.ncmt, row.nsup);
    u64 pervol = nvol > 0 ? (nstore + nvol - 1) / nvol : 0;
    u64 holdmb = row.maxholdmb ? u64(row.maxholdmb) : u64(row.retmb);
    u64 storemb = u64(row.retmb) + holdmb + u64(row.cmtfloormb) + u64(i32_Max(row.cmtsegmb, 0));
    u64 limitmb = u64(maxgb) * 1000 * 80 / 100;
    if (nvol == 0 || maxgb == 0) {
        // no store, or a volume of unknown size
    } else if (row.retmb == 0) {
        ret << "retmb:0 keeps every record, so the store volumes fill; set retmb to a budget they hold"
            << Keyval("maxgb", maxgb)
            << Keyval("store_per_vol", pervol)
            << Keyval("max_retmb", MaxRetmb(row, pervol, limitmb));
    } else if (pervol * storemb > limitmb) {
        ret << "retention does not fit the store volumes: their stores would pass 80% of a volume"
            << Keyval("retmb", row.retmb)
            << Keyval("maxholdmb", holdmb)
            << Keyval("store_per_vol", pervol)
            << Keyval("need_mb", pervol * storemb)
            << Keyval("maxgb", maxgb)
            << Keyval("max_retmb", MaxRetmb(row, pervol, limitmb));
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

// Write to KEY the uncut key under which the field FLD of a keyed index files message
// PAYLOAD, and return true when the field reads a key.  The field reads the message in
// a response envelope (UnwrapResponse), and an empty key is not a key.  The indexer of
// the store and the ACL judges of the gateway (lib_x2::IndexKeyMaybe,
// x2gw::StreamKeyMaybe) read the key of a record with this function.  Thus a judge
// examines a key where the store holds it.
bool lib_x2prot::IndexfldPayloadKeyMaybe(const x2::Indexfld &fld, ams::MsgHeader &payload, algo::cstring &key) {
    bool ret = lib_x2prot::IndexfldKeyMaybe(fld, lib_x2prot::UnwrapResponse(payload), key);
    return ret && ch_N(key) > 0;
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

// True when a gateway answered its node -ssim probe: its x2cli exited (STATUS, a wait
// status) with at least one x2rest.Node row in OUT.  The exit code does not count: with a
// node recorded down, every live gateway's reply holds that node's processes' errors and
// x2cli exits 1, while the reply still gives the cluster's node view.  A child killed on
// its timeout ends on a signal and never answers.
static bool GwAnswerQ(i32 status, algo::strptr out) {
    bool ret = false;
    ind_beg(algo::Line_curs, line, out) {
        x2rest::Node row;
        ret = ret || (WIFEXITED(status) && x2rest::Node_ReadStrptrMaybe(row, line));
    }ind_end;
    return ret;
}

// Set the state of each row of NODE from OUT, one gateway's node -ssim reply: the worst
// state any x2rest.Node row gives the node (a row other than up overrides), as x2diag's
// node diagnostic reads it, and unknown for a node the reply does not name.  x2 names a
// node without its topology, so TOPO qualifies the name to a key of x2db.x2node.
static void ReadNodeView(algo::strptr topo, algo::strptr out, algo::aryptr<report::x2diag_node> node) {
    for (int i = 0; i < elems_N(node); i++) {
        node[i].state = "";
    }
    ind_beg(algo::Line_curs, line, out) {
        x2rest::Node row;
        if (x2rest::Node_ReadStrptrMaybe(row, line)) {
            tempstr key(tempstr() << topo << "." << row.node);
            for (int i = 0; i < elems_N(node); i++) {
                bool take = node[i].node == key && (node[i].state == "" || row.state != "up");
                if (take) {
                    node[i].state = row.state;
                }
            }
        }
    }ind_end;
    for (int i = 0; i < elems_N(node); i++) {
        if (node[i].state == "") {
            node[i].state = "unknown";
        }
    }
}

// Judge the gateways of topology TOPO from one node -ssim probe each, the gate a roll waits
// on (x2diag gateway).  PROBE holds one row per
// gateway: the gateway and its node, its x2cli's exit status and the reply; NODE one row per
// node of the topology.  A gateway answers when GwAnswerQ.  The node view is the reply of the
// first gateway in PROBE order that answered (ReadNodeView); with none, every node is unknown.
// A gateway that does not answer is silent when its node reads up, else down: a gateway can
// stop answering commands while x2 records its node up (seen on EKS: cmd_stall after a pod
// restart), and only a command to that gateway shows it.  Set the state of each row of PROBE
// and NODE, and HEALTH: healthy when a gateway answered, every node reads up and every
// gateway answers.
void lib_x2prot::JudgeGwprobe(algo::strptr topo, algo::aryptr<lib_x2prot::Gwprobe> probe, algo::aryptr<report::x2diag_node> node, report::x2diag_gwhealth &health) {
    lib_x2prot::Gwprobe *view = NULL;
    for (int i = 0; i < elems_N(probe); i++) {
        if (!view && GwAnswerQ(probe[i].status, probe[i].out)) {
            view = &probe[i];
        }
    }
    ReadNodeView(topo, view ? strptr(view->out) : strptr(), node);
    health = report::x2diag_gwhealth();
    health.ngw = elems_N(probe);
    health.nnode = elems_N(node);
    for (int i = 0; i < elems_N(node); i++) {
        health.nup += node[i].state == "up";
    }
    for (int i = 0; i < elems_N(probe); i++) {
        report::x2diag_gw &gw = probe[i].gw;
        bool nodeup = false;
        for (int j = 0; j < elems_N(node); j++) {
            nodeup = nodeup || (node[j].node == gw.node && node[j].state == "up");
        }
        bool answered = GwAnswerQ(probe[i].status, probe[i].out);
        gw.state = answered ? "answers" : nodeup ? "silent" : "down";
        health.nanswer += answered;
    }
    health.healthy = health.nanswer > 0 && health.nup == health.nnode && health.nanswer == health.ngw;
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

// -----------------------------------------------------------------------------

// The host file that states the cycle counter's rate in kHz, where the kernel exports none (an
// EC2 guest): the deploy writes the rate the kernel measured at boot, and a node's containers
// mount it.  An x2 process and an x2bench worker name it to algo_lib::RequireKernelCpuHz.
algo::strptr lib_x2prot::GetTscFreqPath() {
    return "/etc/x2.d/tscfreq_khz";
}
