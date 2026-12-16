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
// Header: include/lib_x2prot.h
//

#pragma once
#include "include/lib_prot.h"
#include "include/gen/lib_x2prot_gen.h"
#include "include/gen/lib_x2prot_gen.inl.h"
// the msgrange parser API references x2::Seqexpr / x2::Msgrange
#include "include/gen/x2_gen.h"
#include "include/gen/x2_gen.inl.h"
#include "include/gen/x2db_gen.h"
#include "include/gen/x2db_gen.inl.h"
// an openacr layout is read as gendb.msg and gendb.msgfield rows
#include "include/gen/gendb_gen.h"
#include "include/gen/gendb_gen.inl.h"

namespace lib_x2prot {
    // A record occupies one stream axis per seq field on x2.Txnmsg: the
    // partition, the user stream, and the lane.  StreamAxes writes at most one
    // entry per axis, so every buffer a caller hands it is this long, and
    // x2txn bounds its embedded index entries by the same number.
    enum {
        n_stream_axis = 3
    };
}

namespace lib_x2prot { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_x2prot/fabric.cpp
    //

    // Return the path of the fabric cookie of the instance in INITDIR.
    tempstr FabricCookiePath(algo::strptr initdir);

    // Write a fresh random fabric cookie to PATH, replacing any cookie there
    // (FabricCookieWrite).  Return false, with errno set, when the random source or a write
    // fails.  A cookie is never 0, which reads as no cookie.
    bool FabricCookieMint(algo::strptr path);

    // Return whether the cookie file at PATH is readable by its owner alone: a regular
    // file that grants its group and others nothing.  A copied cookie that keeps a wider
    // mode fails, so the copy gets its mode before any process trusts it.
    bool FabricCookiePrivateQ(algo::strptr path);

    // Read the fabric cookie at PATH into COOKIE.  Return false when the file is missing
    // or holds no cookie: anything but 16 hex digits, or zero.
    bool FabricCookieRead(algo::strptr path, u64 &cookie);

    // -------------------------------------------------------------------
    // cpp/lib_x2prot/lib_x2prot.cpp
    //

    // Recover the logical stream id from STREAM_ID by setting its lane axis absent,
    // the inverse of EphemeralId.  Every consumer that needs the stream of a write
    // handle strips it here.
    x2::StreamId StripEphemeralId(x2::StreamId stream_id);

    // Form the ephemeral write-handle id for STREAM_ID: the stream id with the lane
    // axis set to LANE, the issuing node.  The gateway stamps a client's write handle
    // this way so its produce, sync and close barriers name the handle.  No stream
    // carries both a stream and a lane axis, so a handle id collides with none; its
    // lane is the one the submissions ride when the appender is remote.
    x2::StreamId EphemeralId(x2::StreamId stream_id, u16 lane);

    // TRUE if STREAM_ID is an ephemeral write handle: both the stream and lane axes
    // present, which no stream has.
    bool EphemeralQ(x2::StreamId stream_id);

    // The X2 User-Gateway protocol signature this binary speaks, as the digest the
    // connect messages carry.  Every process that links this library dispatches on
    // lib_x2prot.Client, so a zero answer is a build fault: the table was not loaded.
    algo::Signature GetClientSignature();

    // Return the X2 protocol version this binary speaks, the version of namespace x2
    // in dmmeta.nsversion.
    x2::Protover GetProtover();

    // Decide whether a gateway of protocol version OWN and signature OWN_SIGNATURE
    // serves a client of PROTOVER and SIGNATURE (null when it has none).  Return true
    // for a client with the gateway's major and a minor at most its own.  A client at
    // the gateway's version whose non-null signature differs was built from a schema
    // that changed without a new version, and is refused.  On refusal, append to TEXT
    // a reason that names both versions.
    bool CheckProtover(x2::Protover own, algo::Signature own_signature, x2::Protover protover, algo::Signature signature, cstring &text);

    // Allow setting TARGET, but only once.
    // NULL -> NULL : true
    // NULL -> !NULL : true, store
    // !NULL -> NULL : true
    // !NULL -> !NULL == : true
    // !NULL -> !NULL != : false
    bool LockFsid(algo::Uuid &target, const algo::Uuid &fsid);

    // Lock TARGET to the identity FSID spells, for a caller holding the text form.
    // An unparseable spelling is refused, since a caller that named an fsid meant to
    // name one.  The empty string is the caller who named none.
    bool LockFsid(algo::Uuid &target, algo::strptr fsid);

    // Bytes of a node cache budget of TOTAL_BYTES that one of the NTXN txns on the
    // node holds: the budget divided evenly among them.
    // One figure sizes both a txn's cache and its memory reservation, because a txn
    // that evicts at the whole figure while its reservation covers a fraction of it
    // outgrows the reservation under load.  The topology sizes each txn's board by
    // this, and each txn sizes its cache by it, so the two agree.
    u64 TxnCacheShare(u64 total_bytes, int ntxn);

    // Return the bytes of dedup windows that each of the NTXN txns of a node may
    // hold, under a node dedup budget of DEDUPMB MB (10^6) and a node cache budget of
    // RXCACHEMB MB.  A DEDUPMB of zero takes an eighth of RXCACHEMB: 768 MB a txn at
    // the field defaults.  The topology adds this share to each txn's memory
    // reservation, and each txn evicts its windows' keys at it, so the two agree.
    // The share is at most 16 GB.  A txn sizes one hash for every key its share can
    // hold (x2txn::DedupBudgetInit), and a hash of 2^29 buckets takes 4 GiB of
    // bucket pointers, which the hash's u32 size wraps to zero.  At about a hundred
    // bytes a key, 16 GB holds about 150M keys, so the hash stays at 2^28 buckets.
    u64 TxnDedupShare(u32 dedupmb, u32 rxcachemb, int ntxn);

    // Return the cache budget a node runs with, in MB: MB, a budget the topology states, at
    // PCT percent (topo cachepct, the share of the stated budgets that x2topo found the hosts
    // hold), floored at 1.  A budget of zero or less keeps its meaning (off, or derived from
    // another budget), so the cut returns it as it is.
    i64 CutMb(i64 mb, u32 pct);

    // Return the cache budget of a node's txns in MB: RXCACHEMB, the topology's stated
    // rxcachemb, floored at 1 and cut to PCT percent (topo cachepct).
    u32 RxcacheMb(u32 rxcachemb, u32 pct);

    // Bytes of a node board of BOARD_BYTES that one of the NTXN txns maps for its
    // readers, within a node cache of CACHE_BYTES.  The board divides between the
    // txns as the cache does (TxnCacheShare), and a txn's board is at most its cache
    // share, since the board holds the newest part of that cache.  The rest of the
    // share is the txn's private board.
    u64 TxnBoardShare(u64 board_bytes, u64 cache_bytes, int ntxn);

    // Size of a cache chunk, the block a record is cached in, for a deployment whose
    // payload allowance is MAXPAYLOAD bytes: 128 KB, or the allowance plus room for
    // the record's headers where larger, so a chunk holds the largest record admitted.
    u32 CacheBlockSize(u32 maxpayload);

    // Return the largest message the segment of GRP carries in topology TOPO.  A lane that carries
    // a record (txnall, txnpr, and prtxn's data lane) takes the payload allowance, a board a cache
    // block, and every other lane 4096, one frame.  The lanes follow the topology a process boots
    // with, so a change of maxpayload reaches them at the next full restart.
    u32 ShmMaxmsg(x2db::Topo &topo, ams::GrpId grp);

    // Return the body of the segment of GRP in topology TOPO, before the ring or board geometry
    // (lib_ams::ShmSize, lib_ams::BoardSize) adds its header and overflow.  A board is the txn's
    // share of boardmb, at most its share of rxcachemb.  A loopback topology is one machine, so a
    // ring absorbs less and a quarter suffices.
    u64 ShmBody(x2db::Topo &topo, ams::GrpId grp);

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
    u32 PartPerTxnN(i32 npart, i32 nsup, i32 txnpernode);

    // Return how many module processes of a node may write to one partition through
    // its txn there, each holding up to a grant step of the partition's band unspent:
    // GWPERNODE gateways, TXNPERNODE txns, CMTPERNODE committers, a supervisor and a
    // monitor.  Userprocs write through the same band, and the topology does not
    // bound their number, so they are not counted.
    u32 PartWriterN(i32 gwpernode, i32 txnpernode, i32 cmtpernode);

    // Return the bytes a writer's grant runs ahead of its charged offset: 256 KB, the
    // smallest lead that keeps a writer at full rate while its next grant is on the
    // way.  The payload allowance leaves it alone: a data grant also covers the head of
    // the writer's queue (x2txn::GrantWantN), so one record past a step still goes, and
    // a larger allowance queues no more bytes.
    u32 GrantStepBytes();

    // Return the bytes of control-plane publishes a writer sends together: 8 KB, a few requests to
    // /sys/req with their answer bounds.  A control grant runs this far past what the writer holds
    // queued, and a writer holds a queued burst up to this size until its credit covers all of it, so
    // requests a client sends together ride one publish and reach /sys/cmd in one record.
    u32 GrantBurstBytes();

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
    u64 BandBytes(u64 nchunk, u32 chunk_size, u32 npart);

    // Return the bytes of a partition band of BAND bytes that its data never spends: the control
    // reserve, an eighth of the band and at least one chunk of CHUNK_SIZE bytes.  A control writer's
    // grant waits until its lead reaches a chunk (x2txn::GrantStarvedQ), and a band held by stuck
    // data frees nothing, so a reserve below a chunk would starve the operator's command.
    u64 BandReserveBytes(u64 band, u32 chunk_size);

    // Return the bytes of a partition band of BAND bytes that only root's control-plane traffic
    // spends: the root slice of the control reserve (BandReserveBytes), a quarter of the reserve and
    // at least one chunk of CHUNK_SIZE bytes, never more than the reserve.  Non-root control traffic
    // stops a root slice short of the band, so while a storage hold frees nothing, standing sessions
    // spend the rest of the reserve and root's command still finds a chunk of lead
    // (x2txn::GrantStarvedQ).
    u64 RootReserveBytes(u64 band, u32 chunk_size);

    // Return how many chunks the readers' lanes of a txn may pin together, of NCHUNK
    // chunks its boards hold, when its protect classes may hold up to NPROTECT chunks
    // and its reserve class up to NRESERVE: what is left past both, less one.
    // A reader that stops pins every chunk its lane references.  Stopped committers
    // whose partitions keep sequencing pin chunks the live class can no longer evict,
    // and a protect class then finds none for a record the txn promised to save.  The
    // chunks left past the protect classes, the reserve and the pins are what a
    // protect class takes from, and the one chunk kept back makes that at least one.
    // A reference past the count goes by copy.
    u64 PinCapN(u64 nchunk, u64 nprotect, u64 nreserve);

    // Return why ATTR of topology ROW lies outside its floor MIN or its ceiling MAX,
    // naming the bound, or an empty string when it lies inside.  A zero MAX is no
    // ceiling.  The value is judged as the field holds it; its reader refuses a decimal value
    // outside the field's type.  topo
    // -update and x2topo -check both refuse through this, so a generated topology
    // could also be moved to live.
    tempstr CheckTopoattrBound(x2db::Topo &row, algo::strptr attr, u64 min, u64 max);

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
    u64 TopoBandBytes(x2db::Topo &row);

    // Return the bytes of one partition band at a txn of a topology of MAXPAYLOAD, NPART, NSUP,
    // TXNPERNODE and RXCACHEMB, the cache budget the txns run with (RxcacheMb), for a caller that holds
    // them in a record of its own (lib_x2::TopoBandBytes).
    u64 TopoBandBytes(u32 maxpayload, i32 npart, i32 nsup, i32 txnpernode, u32 rxcachemb);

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
    tempstr CheckBand(x2db::Topo &row);

    // Return why ROW's fields cannot stand together, or an empty string.  A partition
    // count past the partition axis of a stream id is refused first, the band last.
    tempstr CheckTopoRelation(x2db::Topo &row);

    // Return the partition stores one node holds when the topology's NPART partitions of NCMT
    // copies spread evenly over NSUP nodes: one store of partition 0 on every node, and the copies
    // of the others shared out.  A copy count past the node count counts each node once.
    u32 NodeStoreN(i32 npart, i32 ncmt, i32 nsup);

    // Return why the retention of ROW does not fit a node of NVOL store volumes, the smallest of
    // MAXGB GB, or an empty string.  A committer places stores on its volumes in turn and reads no
    // free space, so a volume takes its share of the node's stores (NodeStoreN), and each store
    // grows to retmb, plus a principal's cuts (maxholdmb, 0 = retmb), plus the bytes a lagging copy
    // holds back (cmtfloormb), plus the open segment (cmtsegmb).  That sum stays within 80% of the
    // volume, below space_low, so a cluster under steady load raises no space alarm.  retmb 0 keeps
    // every record and fills a volume of any size, so it is refused once a volume states a size.
    // A MAXGB of 0 is a volume of unknown size and an NVOL of 0 a node with no store; both pass.
    // x2topo -check, topo -update and part -create refuse through this.
    tempstr CheckRetainFit(x2db::Topo &row, u32 nvol, u32 maxgb);

    // Return why a size budget of RETMB MB cannot stand beside commit segments of
    // CMTSEGMB MB, or an empty string when it can.  Retention drops whole segments
    // and never the active one, so a store that holds fewer than four segments cannot
    // rotate, and a store with no segment size has nothing to drop.  A RETMB of 0 is
    // no budget and always passes.  x2topo -check, topo -update and part -update all
    // refuse through this.
    tempstr CheckRetmb(u32 retmb, i32 cmtsegmb);

    // The session timeout, ms, a gateway arms for a consumer-protocol member of
    // topology ROW: kafkasessionms, clamped to the heartbeat ceiling maxhbtimeout
    // (seconds) when set.
    i64 KafkaSessionMs(x2db::Topo &row);

    // The interval, ms, a gateway tells a consumer-protocol member of topology ROW to
    // heartbeat at: kafkahbms, bounded to a third of the session timeout
    // (KafkaSessionMs), so a member has two heartbeats to miss before it times out.
    i64 KafkaHbMs(x2db::Topo &row);

    // TRUE when CFG is the index NAME over the stream STREAM_ID.  A name is unique
    // among one stream's indexes, so an index is identified as <path>:<name>; two
    // streams may each hold an index of the same name.
    bool IndexNamedQ(const x2::Index &cfg, x2::StreamId stream_id, algo::strptr name);

    // TRUE when NAME can be the name of a multires index: not empty, no slash, and no
    // leading dot.  A resolution's store is the directory res.<stream>.<name> under
    // the declaring store, and the waiter removes it when the stream is forgotten, so
    // a name with a slash or a dot component would reach another directory.  The
    // index command and the store both ask this one rule.
    bool ResolutionNameQ(algo::strptr name);

    // TRUE when FLD is a field of the index CFG: the same stream and the same index.
    bool IndexfldOfQ(const x2::Indexfld &fld, const x2::Index &cfg);

    // Copy into CFG the fields MSG declares: the index's name, stream, keyspace and
    // type.  CFG's defrag and bufsize stay, since they arrive on x2.IndexDefragMsg,
    // and the key fields arrive on x2.IndexFldMsg.
    void CopyIndexDecl(x2::Index &cfg, const x2::IndexMsg &msg);

    // Copy into MSG the fields of CFG that x2.IndexMsg declares, the inverse of
    // CopyIndexDecl.
    void CopyIndexMsg(x2::IndexMsg &msg, const x2::Index &cfg);

    // Copy into FLD the index field MSG adds.
    void CopyIndexfld(x2::Indexfld &fld, const x2::IndexFldMsg &msg);

    // Copy into MSG the index field FLD, the inverse of CopyIndexfld.
    void CopyIndexFldMsg(x2::IndexFldMsg &msg, const x2::Indexfld &fld);

    // Write to KEY the bytes of the field FLD in MSG, and return whether MSG is of the
    // field's type and holds it.  The field's layout (algo.Fldtype) says where the
    // bytes are: an inline array or string at its offset, a varlen between the end
    // fields amc adds, or a computed field, which a reader knows by name.  An
    // unsigned integer field is its value as eight bytes, most significant first
    // (IdKeyAppend), so its keys sort by number.  Every bound comes off the wire, so a
    // field reaching past the message is refused and KEY is empty, whatever offset
    // and width the field claims.
    bool IndexfldKeyMaybe(const x2::Indexfld &fld, ams::MsgHeader &msg, algo::cstring &key);

    // Write to KEY the uncut key under which the field FLD of a keyed index files message
    // PAYLOAD, and return true when the field reads a key.  The field reads the message in
    // a response envelope (UnwrapResponse), and an empty key is not a key.  The indexer of
    // the store and the ACL judges of the gateway (lib_x2::IndexKeyMaybe,
    // x2gw::StreamKeyMaybe) read the key of a record with this function.  Thus a judge
    // examines a key where the store holds it.
    bool IndexfldPayloadKeyMaybe(const x2::Indexfld &fld, ams::MsgHeader &payload, algo::cstring &key);

    // TRUE when an index whose keys are at most KEYLEN bytes wide cuts KEY: KEY is
    // longer than KEYLEN, so the index holds its first KEYLEN bytes, shared with every
    // key that begins the same way.  An index of width 0 holds every key whole.
    bool KeyCutQ(algo::strptr key, u32 keylen);

    // Return the key that an index whose keys are at most KEYLEN bytes wide holds KEY
    // under: KEY whole when it fits or KEYLEN is 0, else its first KEYLEN bytes.  A
    // read of KEY is authorized at that key.
    algo::strptr KeyCut(algo::strptr key, u32 keylen);

    // Append to OUT the key an index keeps the unsigned integer ID under: its eight
    // bytes, most significant first, so the keys sort by number.
    void IdKeyAppend(algo::cstring &out, u64 id);

    // Set ID to the unsigned integer KEY holds, a key IdKeyAppend wrote, and return
    // whether KEY is eight bytes long.
    bool IdKeyMaybe(algo::strptr key, u64 &id);

    // Set ID to the id that KEY, a reader's key of a dense index, names, and return
    // whether KEY is that id in decimal: digits alone, no leading zero but in 0
    // itself, at most 2^64-1.  One id then has one key, so the gateway judges a grant
    // at the same key whose id the store reads.
    bool DecimalIdMaybe(algo::strptr key, u64 &id);

    // Set ID to the unsigned integer the field FLD holds in MSG, and return whether
    // MSG is of the field's type and holds it.  A fixed_be field reads big-endian and
    // every other one natively.  A field reaching past the message is refused, since
    // its offset came off a control record.
    bool IndexfldIdMaybe(const x2::Indexfld &fld, ams::MsgHeader &msg, u64 &id);

    // Return x2.KeyedMsg/key as a field of the index NAME over STREAM_ID: the key a
    // keyed message carries, ahead of its payload.  The layout comes from the
    // compiled-in struct, and gendb.msgfield publishes the same row (atf_unit
    // lib_x2prot.KeyedIndexfld holds the two equal).
    x2::Indexfld GetKeyedMsgKeyfld(x2::StreamId stream_id, algo::strptr name);

    // Return x2.MetricBlockMsg/metric as a field of the index NAME over STREAM_ID:
    // the metric a block of bars belongs to.  The layout comes from the compiled-in
    // struct, and gendb.msgfield publishes the same row.
    x2::Indexfld GetMetricBlockKeyfld(x2::StreamId stream_id, algo::strptr name);

    // Return x2.SsimMsg/pkey as a field of the index NAME over STREAM_ID: the key of
    // the ssim row a message carries, which x2::pkey_Get computes.
    x2::Indexfld GetSsimMsgPkeyfld(x2::StreamId stream_id, algo::strptr name);

    // TRUE when FLD reads a string of bytes, which a sparse index takes as a key: an
    // inline array or string of char, a varlen of char or u8, or a computed field a
    // reader of x2 knows (x2.SsimMsg/pkey).
    bool IndexfldBytesQ(const x2::Indexfld &fld);

    // TRUE when FLD reads an unsigned integer, which a dense index takes as an id.
    bool IndexfldIntQ(const x2::Indexfld &fld);

    // Return true when LINE is a stderr line that the gateway writes when a command gave no answer
    // within CmdDeadline (x2gw::Cmdreq_Answer, Cmdreq_Timeout): every such line starts "timed out: ".
    // A refusal and a node recorded down answer in other words, so a client tells a slow command
    // from a refused one here.
    bool CmdTimedOutQ(algo::strptr line);

    // The gateway's answer deadline, in seconds: how long x2gw gives a command, and an
    // acked publish, before it answers Request_timeout.  It is 10s in a release run,
    // and any positive X2CMDDEADLINE replaces it, so an instrumented run several times
    // slower waits longer.  The gateway enforces it and a client waiting on an answer
    // bounds its wait by it, so both read it here.
    double CmdDeadline();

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
    void JudgeGwprobe(algo::strptr topo, algo::aryptr<lib_x2prot::Gwprobe> probe, algo::aryptr<report::x2diag_node> node, report::x2diag_gwhealth &health);

    // Return the node name NODE stands for: node-2 for the index 2, and NODE as given
    // otherwise, a name (node-2) or a key (dev2.node-2).
    tempstr NodeName(algo::strptr node);

    // Overwrite in read request MSG what a userproc's lane may not state, when LANE_PROC_ID, the proc
    // that writes the lane MSG arrived on, is a userproc; a module's message is untouched.  The proc
    // ids become the lane writer's, so a cursor, its cancel and its delivery are the child's own.  The
    // role becomes read, the one role a reader holds, so the child never poses as a committer.  The
    // stream end is cleared, because the txn notes the end a request carries, and an end comes only
    // from the stream's appender: a txn that does not know a closed child's end asks the appender
    // for it (x2txn::EndAsk).
    // The child still maps the slot after a reader takes the message, so the stamp holds only
    // because MSG is the reader's private copy (lib_ams::CopyIn).
    void UserprocReadreqStamp(ams::ProcId lane_proc_id, x2::ReadreqMsg &msg);

    // The host file that states the cycle counter's rate in kHz, where the kernel exports none (an
    // EC2 guest): the deploy writes the rate the kernel measured at boot, and a node's containers
    // mount it.  An x2 process and an x2bench worker name it to algo_lib::RequireKernelCpuHz.
    algo::strptr GetTscFreqPath();

    // -------------------------------------------------------------------
    // cpp/lib_x2prot/metric.cpp
    //

    // Return the bar covering the period of EARLIER followed by the period of LATER:
    // the least and greatest value of the two, the end value of LATER, the sums of
    // their seconds and counts, and their sums, each measured again from the merged
    // minimum.  A sum past 2^64 stays at the largest u64, so the mean reads low,
    // toward the minimum, and the longer the bar the closer to it.
    x2::MetricBar MergeMetricBar(x2::MetricBar &earlier, x2::MetricBar &later);

    // Return the single bar of the coarser resolution that the bars BAR, in time
    // order, aggregate into.  An empty BAR returns a bar of zeros.
    x2::MetricBar AggregateMetricBar(algo::aryptr<x2::MetricBar> bar);

    // Append the encoding of the bars BAR, in time order, to OUT, as
    // x2.MetricBlockMsg.data carries them, with DIGITS, the decimal digits of their
    // values (MetricValueMaybe), from 0 to 9.  The message's nbar carries the count.
    void EncodeMetricBar(algo::ByteAry &out, algo::aryptr<x2::MetricBar> bar, int digits);

    // Decode DATA, the encoding of x2.MetricBlockMsg.data, into the bars BAR, one for
    // each element, and their decimal digits into OUT_DIGITS.  Return true when DATA
    // holds exactly elems_N(BAR) bars, followed by nothing or by digits from 1 to 9;
    // on false, BAR and OUT_DIGITS are unspecified.
    bool DecodeMetricBar(algo::memptr data, algo::aryptr<x2::MetricBar> bar, int &out_digits);

    // Encode VALUE into OUT as a bar's value of DIGITS decimal digits:
    // round(VALUE * 10^DIGITS).  Return whether it fits, which is when the rounded
    // magnitude stays below 2^53, so a double, and a TypeScript number, holds it
    // exactly.  NaN and infinity do not fit.
    bool MetricValueMaybe(double value, int digits, i64 &out);

    // Append VALUE, a bar's value of DIGITS decimal digits (MetricValueMaybe), to
    // OUT as a decimal with DIGITS places.
    void MetricValue_Print(i64 value, int digits, algo::cstring &out);

    // -------------------------------------------------------------------
    // cpp/lib_x2prot/msgrange.cpp
    //

    // Split "stream@range" into NAME and RANGE.  Without '@', NAME = INPUT and RANGE
    // is empty.  A trailing '@' gives an empty RANGE; callers treat it as malformed.
    void SplitStreamSpec(algo::strptr input, algo::tempstr &name, algo::tempstr &range);

    // Decode IN, the text of a bracket in a key address, into OUT, and return false
    // when it holds a malformed escape.  A key is bytes, and a bracket writes each
    // byte as itself or as `%` and two hex digits, so `%5D` is a `]` and `%25` a
    // `%`.  A `%` with nothing after it ends a prefix: it sets PREFIX and adds no
    // byte.  A `%` followed by anything but two hex digits is malformed.
    bool KeyDecodeMaybe(algo::strptr in, algo::cstring &out, bool &prefix);

    // Append KEY to OUT in the form a bracket of a key address holds it, the
    // inverse of KeyDecodeMaybe: `%`, `]` and every control byte are written as
    // `%` and two hex digits, and every other byte as itself.
    void KeyEncode(algo::strptr key, algo::cstring &out);

    // Return the first key past every key that starts with PREFIX, the end of the
    // key range a prefix names, or an empty key, an open end, when no key follows
    // them all.  Keys sort by their bytes, so the end is PREFIX with its trailing
    // 0xff bytes dropped and its last byte raised by one.  An empty prefix, or one
    // of 0xff bytes alone, starts every key to the last.
    algo::tempstr KeyPrefixEnd(algo::strptr prefix);

    // Return the longest prefix of LO that every key from LO up to HI, HI
    // excluded, starts with: the key address that names every key of the range.
    // An empty HI is an open end.  A prefix p covers the range when HI is at most
    // KeyPrefixEnd(p), the first key past every key p starts, so the range a prefix
    // read [p%] asks for gives p back, and a range of keys with nothing in common
    // gives the empty prefix, every key of the index.
    algo::tempstr KeyRangePrefix(algo::strptr lo, algo::strptr hi);

    // Split SPEC, a stream address, into NAME, the path it names, RANGE, the
    // position range after its `@`, and KEYSPEC, the keys it names, and return
    // false when its key part is malformed.  The grammar is
    //
    // <path>[@<range>]
    // <path>[@<range>][:<index>][<key>]
    // <path>[@<range>][:<index>][<prefix>%]
    // <path>[@<range>][:<index>][<beg>]..[<end>]
    // <path>[@<range>][:<index>][<key>|<prefix>%]@<histrange>
    //
    // The first of `@`, `:` and `[` ends a path, since a path name holds none of them
    // (lib_x2::ReservedChar), and the first `:` or `[` ends a range.  A range ahead of a key part is the reader's own bound on how its read
    // ends, as `@..eof` ends a watch once its snapshot has arrived.  A key runs to the
    // first `]` after its `[`, so it may hold any character, `..` and `@` included,
    // and a second bracket after `..` names the key past the range.  An empty bracket
    // is an open bound.  An @ after one key names positions of that key's history, so
    // `s[k]@-10..` is the key's last ten values and `s:index[5]@-10..` the last ten
    // records of id 5.  An address with no bracket names no keys, and an index named
    // with no bracket is malformed.
    bool SplitKeyAddr(algo::strptr spec, algo::tempstr &name, algo::tempstr &range, x2::Keyspec &keyspec);

    // The address of PATH followed by the key part KEYSPEC states, the inverse of
    // SplitKeyAddr: each key encoded (KeyEncode), a prefix closed by `%`, and the
    // prefix of every key written `[]`.
    algo::tempstr KeyAddrStr(algo::strptr path, x2::Keyspec &keyspec);

    // Return the address of the keys of the stream PATH named by KEY: every key
    // that starts with KEY when PREFIX is set, and KEY alone when it is clear, with
    // KEY encoded (KeyAddrStr).  With FOLLOW the address follows those keys (`@..`),
    // and without it reads each one's newest record once.
    algo::tempstr MakeKeyAddr(algo::strptr path, algo::strptr key, bool prefix, bool follow);

    // Turn KEYSPEC, a key address, into the key range a reader asks for.  One key
    // is a range whose two ends are that key, which the committer reads by the
    // index's own rule, cut to the index's width or taken as an id; the reader does
    // not know which the index takes.  A prefix is the range from the prefix to the
    // first key past every key it starts (KeyPrefixEnd), so the empty prefix is the
    // open range of every key the index holds.  A key's history stays a read of
    // that one key.  A follow keeps the prefix: the client sends it in
    // x2.UGFollowKeyMsg with its prefix flag.
    void KeyAddrRange(x2::Keyspec &keyspec);

    // Parse IN, one endpoint of a position range, into OUT, and return whether IN
    // is one.  The forms are
    // <integer>                 absolute, base=N, off=0
    // -<integer>                eof-relative shorthand: symbol=eof, off=-N
    // eof | inf                 symbol=eof/inf, base=0, off=0
    // eof('+'|'-')<integer>     symbol=eof, off=+/-N
    // inf('+'|'-')<integer>     rejected (inf does not take an offset)
    // <integer>('+'|'-')<integer>   symbol=abs, base=N, off=+/-M
    // At most one '+' or '-' (after the optional leading '-' for the eof-shorthand).
    // Return false on empty input, junk after the offset, or anything off-grammar.
    bool Seqexpr_ParseStr(algo::strptr in, x2::Seqexpr &out);

    // Parse a Msgrange from IN.  Grammar:
    // ""              -> whole stream, [open, eof)
    // <seq>           -> single message @seq
    // <seq>..         -> [seq, inf), follow
    // ..<seq>         -> [open, seq)
    // <seq>..<seq>    -> [a, b)
    // A missing left endpoint is the `open` symbol, which resolves to the position the
    // open answered with: zero for an ordinary open, the checkpoint's position for a
    // reference open.
    // The single-dash form `A-B` is no range: it parses as a Seqexpr with a negative
    // offset, so `A-B` means seq A-B (eof-relative), not the interval [A,B).
    bool Msgrange_ParseStr(algo::strptr in, x2::Msgrange &out);

    // Resolve R's symbolic endpoints to absolute seqs given CURRENT_EOF, the stream's
    // current end, and OPEN_BEG, the position the matching open says to start at.
    // OPEN_BEG makes a resume work through the same range grammar as every read.  A
    // reader that names a group's reference (`/cut/x/cut^`) states no left endpoint,
    // because the checkpoint states it and the open-ack carries the component's
    // position per stream.  So an unstated left endpoint resolves to OPEN_BEG, and an
    // ordinary open, which answers zero, resolves it to the start of the stream.
    // Negatives clamp to 0.  Single-seq form has end = beg+1.  Follow ranges leave end
    // at INT64_MAX: no upper bound.
    void Msgrange_Resolve(const x2::Msgrange &r, i64 current_eof, i64 open_beg, i64 &beg_seq, i64 &end_seq);

    // TRUE when KEYSPEC follows its key or prefix: its window after the key part is
    // `..`, open at both ends, as in `s[k]@..` and `s[p%]@..`.  A follow reads each
    // key's newest value and then each newer value as it lands, and never ends.
    // Every other window reads the key's history once: `s[k]@-10..` its last ten
    // values, `s[k]@..eof` every value it holds.
    bool KeyFollowQ(x2::Keyspec &keyspec);

    // Set LASTN, START and END to the window of a key's history that RANGE names,
    // in the form an index-record read takes them, and return whether RANGE names
    // one: the newest LASTN entries, or the whole history when it is 0, from index
    // seq START on and before END, or to the end when END is 0.  An empty RANGE is
    // every value; `N` is the one at N, `N..M` those from N up to M, `..M` those
    // before M, `-N..` and `eof-N..` the newest N, and `eof-1` the newest.  A range
    // whose end the history's own eof decides elsewhere, such as `eof-5..eof-2`,
    // needs the eof the reader does not have, and is refused, as is one that
    // follows the history past its end.  A window `N..M` whose end is at or before its
    // start names nothing, and is refused too: an end of 0 would otherwise read as
    // the open end it means on the wire, so `@..0` would read every value.
    bool KeyHistWindowMaybe(algo::strptr range, u64 &lastn, u64 &start, u64 &end);

    // Set TBEG and TEND to the time window of a key's history that RANGE names,
    // `<time>..<time>` such as 2026-11-05T18:00:00Z..2026-11-05T19:00:00Z, and
    // return whether RANGE names one.  An empty end leaves it open, as 0, and a
    // window that ends at or before it starts names nothing.
    bool KeyTimeWindowMaybe(algo::strptr range, algo::UnTime &tbeg, algo::UnTime &tend);

    // Return the path of the Kafka topic NAME, the entry /topic/NAME that holds its stream or
    // its part-N streams.
    tempstr TopicPath(algo::strptr name);

    // Return the name of the topic whose entry PATH is, exactly one component under /topic
    // ("/topic/blah" -> "blah"); empty for "/topic" and for a deeper path.
    tempstr TopicName(algo::strptr path);

    // -------------------------------------------------------------------
    // cpp/lib_x2prot/schema.cpp -- Payload schemas: the schema id, and the fields of an openacr layout
    //

    // Return the id of the schema of kind KIND, message name NAME and text TEXT: the
    // first 128 bits of SHA-256 over the kind's byte, the name, one zero byte and the
    // text.  The zero byte keeps the name apart from the text, since neither a
    // protobuf full name nor a ctype holds one.
    x2::SchemaId GetSchemaId(x2::Schemakind kind, algo::strptr name, algo::strptr text);

    // Return the id of the schema MSG holds.
    x2::SchemaId GetSchemaId(x2::SchemaMsg &msg);

    // Return the first row of the openacr layout TEXT, its gendb.msg row: the text up
    // to its first newline, or all of it when it holds none.
    algo::strptr GetOpenacrFirstRow(algo::strptr text);

    // Read the first row of the openacr layout TEXT into MSG, and return why it
    // cannot lay out an app's message, or an empty string when it can.  The first row
    // is the gendb.msg row of the ctype NAME, and ams.MsgHeader frames the message,
    // since a reader learns a message's type from its first four bytes.
    tempstr OpenacrMsgMaybe(algo::strptr name, algo::strptr text, gendb::Msg &msg);

    // Return why the field ROW of the openacr layout of MSG lies outside the message,
    // or an empty string when it lies inside.  An inline field lies between the
    // header and the message's fixed length.  A varlen field begins at the fixed
    // length, and the fields that end it lie inside the fixed part.  A computed field
    // (cppfunc) occupies no bytes and passes.  A layout comes from a client, so a
    // store and a writer check its fields before they trust an offset.
    tempstr OpenacrFieldMaybe(const gendb::Msg &msg, const gendb::Msgfield &row);

    // Read the first row of the openacr layout TEXT into MSG, and return why the
    // layout cannot lay out an app's message of ctype NAME, or an empty string when it
    // can: its gendb.msg row frames the message by ams.MsgHeader (OpenacrMsgMaybe),
    // every later row is a gendb.msgfield row of that ctype, and every field lies
    // inside the message (OpenacrFieldMaybe).  A reader loads a layout by the same
    // rules, so a layout the office numbers is one every reader can load.
    tempstr OpenacrLayoutMaybe(algo::strptr name, algo::strptr text, gendb::Msg &msg);

    // Fill the layout members of FLD with the field ROW of an app's message whose type
    // number on the cluster is MSGTYPE: its key <ctype>/<field>, MSGTYPE, and the
    // field's fldtype, arg, offset, width and aux, as gendb.msgfield gives them.  The
    // layout's own gendb.msg row holds the app's number, which no record on the
    // cluster carries.  FLD's index and stream stay as they are.
    void OpenacrFieldFill(const gendb::Msgfield &row, u32 msgtype, x2::Indexfld &fld);

    // Return the key on /sys/schema of the record that names the layout the office
    // gave the type number TYPE: appmsg/<type> in decimal.  A layout's own key is its
    // id as a UUID, so the two never meet.
    tempstr GetAppmsgKey(u32 type);

    // Set TYPE to the type number that KEY, a key on /sys/schema, names as
    // appmsg/<type>, and return whether it names one.
    bool AppmsgKeyMaybe(algo::strptr key, u32 &type);

    // Return the id a reader files the /sys/schema record of the type number TYPE
    // under: the hash of the record's key under kind 0, which no stored schema has
    // (SchemaRecordOkQ), so it is no layout's id.  The record names the layout the
    // office gave TYPE (GetAppmsgKey).
    x2::SchemaId GetAppmsgSchemaId(u32 type);

    // Return whether every message of RECORDS, the bytes of a publish to /sys/schema,
    // is a record the stream keeps.  One is a payload schema stored under its own id:
    // an x2.KeyedMsg that is no tombstone, wrapping an x2.SchemaMsg, whose key is that
    // schema's id as x2.SchemaId prints it.  Every reader checks a schema against its
    // key, so a passing write changes nothing a reader holds, and a tombstone, which
    // would delete a schema that records name, never reaches the stream.  So a
    // principal granted w on /sys/schema may register a schema and change nothing a
    // reader holds.  The other record, which only a gateway writes and OWN admits, is
    // the type number the office gave a layout: an x2.SsimMsg insert of its
    // x2db.appmsg row, keyed by GetAppmsgKey of the row's number.  The messages fill
    // RECORDS to its end.  A publish with no message, such as a sync barrier, passes.
    bool SchemaRecordOkQ(algo::memptr records, bool own);

    // -------------------------------------------------------------------
    // cpp/lib_x2prot/scram.cpp
    //

    // The SCRAM mechanisms this build speaks, space-separated, in handshake order;
    // the one place the names are spelled for a list.
    algo::strptr ScramMechList();

    // True when MECH names a SCRAM mechanism this build speaks.
    bool ScramMechQ(algo::strptr mech);

    // Return the head of every password hash the store admits and `x2cli passwd` mints: SHA-512
    // crypt at one cluster-wide cost of 50000 rounds, ten times glibc's default.  One cost for
    // every hash keeps a login's time the same whether or not its account exists, since the
    // gateway hashes a missing account's password against a fixed hash of the same cost.
    algo::strptr PasshashHead();

    // The default iteration count of a credential: Kafka's, which every Kafka client
    // accepts.
    i32 ScramIterationDflt();

    // Bytes of salt a credential is stretched with.
    int ScramSaltLen();

    // True when keys A and B are equal, judged in time that depends on their length
    // alone, so a mismatch reveals nothing about where the proof diverged.
    bool ScramKeyEqualQ(algo::strptr a, algo::strptr b);

    // Append HMAC(KEY, DATA) under MECH's digest to OUT; nothing for an unknown
    // mechanism.
    void ScramHmac(algo::strptr mech, algo::strptr key, algo::strptr data, algo::cstring &out);

    // Append H(DATA), the plain digest of MECH, to OUT; nothing for an unknown
    // mechanism.
    void ScramHash(algo::strptr mech, algo::strptr data, algo::cstring &out);

    // Derive the two keys a server keeps for SALTED_PASSWORD under MECH, as raw bytes:
    // StoredKey = H(HMAC(SaltedPassword, "Client Key")) into STORED_KEY and
    // ServerKey = HMAC(SaltedPassword, "Server Key") into SERVER_KEY.
    void ScramKeyDerive(algo::strptr mech, algo::strptr salted_password, algo::cstring &stored_key, algo::cstring &server_key);

    // The credential for PASSWORD under MECH, stretched with SALT (raw bytes) for
    // ITERATIONS rounds: STORED_KEY and SERVER_KEY as base64, the form the
    // x2db.scramcred row carries.  False for an unknown mechanism or an iteration
    // count below one.  x2cli's passwd runs this at the terminal, so the password
    // stays on the machine it was typed on.
    bool ScramCredential(algo::strptr mech, algo::strptr password, algo::strptr salt, i32 iterations, algo::cstring &stored_key, algo::cstring &server_key);

    // The x2db.scramcred key of USER's credential under MECH: `<user>/<mech>`.
    algo::tempstr ScramcredKey(algo::strptr user, algo::strptr mech);

    // -------------------------------------------------------------------
    // cpp/lib_x2prot/txnmsg.cpp -- The record's coordinates and the messages it carries
    //

    // Fill CONTAINER/SEQ (room for n_stream_axis) with the distinct (stream, position)
    // pairs TXNMSG occupies and return the count.  The primary stream, the log for a
    // sealed record or the lane for an unsealed lane message, comes first.  An axis is
    // listed when its position is assigned (SeqPresentQ) and its stream is not already
    // listed, since a coordinate with an absent axis projects onto a coarser stream.
    // Each position is the first of the TxnmsgSpan positions the record occupies on
    // that axis.
    int StreamAxes(x2::Txnmsg &txnmsg, x2::StreamId *stream_id, algo::SeqType *seq);

    // Return TXNMSG's first position on STREAM_ID, or SeqNone when the record does not
    // occupy it; an unsealed lane message occupies only its lane.  The record occupies
    // TxnmsgSpan positions from the one returned.  The answer is the one StreamAxes
    // lists for STREAM_ID: the first of the primary, stream and lane axes, in that
    // order, whose stream is STREAM_ID and whose position is assigned.
    algo::SeqType StreamSeq(x2::Txnmsg &txnmsg, x2::StreamId stream_id);

    // TRUE when TXNMSG occupies position SEQ on STREAM_ID: the record's first position
    // there is at or below SEQ and its span reaches past it.
    bool TxnmsgCoversQ(x2::Txnmsg &txnmsg, x2::StreamId stream_id, algo::SeqType seq);

    // The message of TXNMSG's payload that starts at position IDX, counted from zero, or NULL
    // when the record spans fewer positions or IDX falls inside a message spanning many (a
    // Kafka batch).
    ams::MsgHeader *TxnmsgMsg(x2::Txnmsg &txnmsg, u32 idx);

    // Write into BUF a record carrying TXNMSG's positions [BEG, END) and return it:
    // TXNMSG's header with every present position advanced by BEG and nmsg set to
    // END-BEG, then the messages covering them back to back.  CURS, a cursor of TXNMSG's
    // payload, points at the message starting at position BEG, so a caller cutting a record
    // into many pieces walks it once: O(END-BEG).  BEG at or past END, END past the record's
    // span, or END inside a message spanning many positions (a Kafka batch) yields NULL and
    // leaves BUF empty.
    x2::Txnmsg *TxnmsgSliceAt(x2::Txnmsg &txnmsg, x2::Txnmsg_payload_curs curs, u32 beg, u32 end, algo::ByteAry &buf);

    // Write into BUF a record carrying TXNMSG's positions [BEG, END) and return it, as
    // TxnmsgSliceAt does, or NULL, BUF empty, when BEG falls inside a message spanning many
    // positions.  A record of many messages is served this way to a reader whose range begins
    // or ends inside it.  O(END): the walk starts at the first message.
    x2::Txnmsg *TxnmsgSlice(x2::Txnmsg &txnmsg, u32 beg, u32 end, algo::ByteAry &buf);

    // Write into DST the IDX-th message MSG of TXNMSG as a record of its own: TXNMSG's
    // header with every present position advanced by IDX and nmsg one, then MSG's
    // bytes.  DST is exactly TxnmsgOneLen(MSG) bytes, allocated by the caller where
    // the record is to live.  Return the record written.  A reader taking a
    // multi-message record one message at a time walks the payload once and calls
    // this per kept message, copying each once; TxnmsgSlice would walk the payload
    // once per message.
    x2::Txnmsg *TxnmsgOneFmt(x2::Txnmsg &txnmsg, ams::MsgHeader &msg, u32 idx, algo::aryptr<u8> dst);

    // Append to BUF the withheld run of N messages of TXNMSG from index IDX on: TXNMSG's
    // header with every present position advanced by IDX, nmsg N, and no message.  A
    // reader that may not read those messages takes this record in their place, so its
    // position moves past them and it is told nothing of them (TxnmsgWithheldQ).  It is
    // the direct lane's form of the gateway's fetch, which leaves a withheld message out
    // and moves the read past it.
    void TxnmsgWithheldAppend(x2::Txnmsg &txnmsg, u32 idx, u32 n, algo::ByteAry &buf);

    // TRUE when TXNMSG is a withheld run (TxnmsgWithheldAppend): it spans its positions and
    // carries no message.
    bool TxnmsgWithheldQ(x2::Txnmsg &txnmsg);

    // The length of the one-message record TxnmsgOneFmt makes of MSG.
    u32 TxnmsgOneLen(ams::MsgHeader &msg);

    // The position past the run TXNMSG covers on STREAM_ID: its first position there
    // plus the positions it spans, or SeqNone when the record does not occupy the
    // stream.  A cursor that consumed the record continues from here.
    algo::SeqType RunEnd(x2::Txnmsg &txnmsg, x2::StreamId stream_id);

    // The number of positions RUN, a run of framed messages back to back, spans: one per message,
    // and an x2.KafkaBatchMsg one per Kafka record it keeps.
    u32 MsgCount(algo::memptr run);

    // Format one record into ALLOC from VALUE and the optional SUBJECT, REPLY, MSGID, HDR, KEY,
    // EXPIRES and EVENT_TIME.
    // The body is an `x2.RawMsg` for a value alone, else an `x2.NatsRecord`; KEYED wraps it in an
    // `x2.KeyedMsg`, and is explicit because an empty key is valid.
    // The producer decides whether a record is keyed, never the key's length: a Kafka record with a
    // present, empty key is keyed. A keyed message wraps at most one message, and the produce drain
    // answers a produce that breaks this Bad_message_shape. The keyed body is formatted straight into
    // the wrapper's tail (x2::GetKeyedWrapAlloc), so a keyed store costs the one allocation an unkeyed
    // one costs.
    void RecordFmtAlloc(const algo::Alloc &alloc, algo::UnTime expires, x2::KeyedFlags flags, strptr subject, strptr reply, strptr msgid, bool keyed, strptr key, strptr value, strptr hdr, algo::UnTime event_time = algo::UnTime());

    // Append to KEYTAB the entry of one Kafka record for x2.KafkaBatchMsg.keytab: a varint, 0 for
    // a record with no key (KEYED false), else the length of KEY doubled, plus TOMB, plus one, then
    // KEY.  TOMB says the record's value is null, which deletes the key.
    void KeytabAppend(algo::ByteAry &keytab, bool keyed, strptr key, bool tomb);

    // TRUE when TXNMSG's payload holds an x2.KafkaBatchMsg, a Kafka batch kept as produced.
    bool TxnmsgBatchQ(x2::Txnmsg &txnmsg);

    // Return TXNMSG with each x2.KafkaBatchMsg of its payload replaced by one message per Kafka
    // record: an x2.KeyedMsg of the record's key, the delete flag its tombstone, and no payload,
    // or for a record with no key an empty x2.RawMsg.  Build it in BUF; a record holding no batch
    // is returned as itself.  The i-th message of the result sits at the i-th position, so the
    // store indexes and compacts the batch's keys and inflates nothing (x2.KafkaBatchMsg.keytab).
    x2::Txnmsg *TxnmsgKeyStubs(x2::Txnmsg &txnmsg, algo::ByteAry &buf);

    // TRUE when header name NAME fits the u16 length prefix of the canonical header
    // form (HdrPairAppend).  A front end whose protocol refuses one record checks every
    // name with it before it accepts the publish.
    bool HdrNameFitQ(algo::strptr name);

    // Append one header pair to OUT in the platform's canonical form: the name's
    // length as a u16, the name, the value's length as a u32, the value.  Values are
    // bytes, so a Kafka binary header value and a NATS text one are stored the same
    // way, and a reader walks the pairs with HdrPairNext.  A name longer than its u16
    // prefix holds (HdrNameFitQ) would make a reader split it into forged pairs, so such
    // a pair is left out and the function returns false.  A JetStream publish and a Kafka
    // produce refuse such a record; an MQTT property name carries a u16 prefix on the
    // wire and always fits; a core NATS publish has no per-message refusal and stores the
    // record without the pair, as it drops a malformed header line.
    bool HdrPairAppend(algo::cstring &out, algo::strptr name, algo::strptr value);

    // Read the next header pair from HDR, canonical form, advancing HDR past it.  NAME
    // and VALUE point into HDR.  FALSE when no whole pair remains, which ends a walk.
    bool HdrPairNext(algo::strptr &hdr, algo::strptr &name, algo::strptr &value);

    // -------------------------------------------------------------------
    // include/lib_x2prot.inl.h
    //

    // Return the message a keyed index reads off PAYLOAD: the message that an
    // x2.ResponseMsg envelope wraps, or PAYLOAD itself.  The office answers a request
    // on /sys/req with an envelope that names the request and carries the answer, and
    // the row inside it is what the key names.
    inline ams::MsgHeader &UnwrapResponse(ams::MsgHeader &payload);

    // Return whether PROC_ID names a module: a static proc of the topology.  A
    // user or ext proc is dynamic, and its row can outlive its process.
    inline bool ModuleQ(ams::ProcId proc_id);

    // Number of positions TXNMSG spans on each axis it occupies: its nmsg, read as
    // one for a record that states none.  A record carries one or more messages,
    // and every position a reader advances over a record advances by this.
    inline u32 TxnmsgSpan(x2::Txnmsg &txnmsg);

    // The first message TXNMSG carries, or NULL when it carries none.  For a reader
    // of a record whose payload is one message by construction -- a lane message
    // wrapping its PubMsg, a header-only stub, a key query's answer that the store cut
    // to the message holding the key, a record a Kafka fetch queued -- directly or
    // through lib_x2::StripTxnmsg and FindKeyedMsg.  Every other reader walks
    // Txnmsg_payload_curs, since a batch carries several, and taking the first of
    // several drops the rest without a diagnostic.
    inline ams::MsgHeader *TxnmsgFirst(x2::Txnmsg &txnmsg);

    // Return the index of the txn, among NTXN per node, that the topology starts
    // partition PART on, on every node of a cluster of NSUP nodes: PART divided by
    // NSUP, modulo NTXN, and 0 when either count is not positive.  Partition P is
    // homed on node P mod NSUP, so the partitions one node homes are P, P + NSUP,
    // P + 2 NSUP and so on, and dividing by NSUP deals them to consecutive txns of
    // that node, which then sequence them in parallel.  Dealing by PART mod NTXN
    // would put every partition a node homes on one txn whenever NTXN equals NSUP.
    // A handover moves a partition off this start (the xpctl rows are the map).
    inline i32 PartTxnIdx(u64 part, i32 nsup, i32 ntxn);

    // Return the multicast address of the group with serial SERIAL in the topology
    // whose id is TOPOID: 238.<topoid>.<serial>, a serial being the group's place in
    // the order the topology's groups were given addresses.  The /8 belongs to this
    // scheme alone, the second octet keeps topologies apart, and the low 16 bits
    // leave one topology room for 64K groups.
    inline u32 McgrpIpv4(u32 topoid, u32 serial);

    // Return the size of the electorate a topology of NNODE nodes starts with:
    // the count of lowest node indices that x2topo marks as voters, and the count a
    // partition's election takes its majority over until an operator changes the
    // marks.
    //
    // The problem, by example.  A cluster runs on one node, and a second node is
    // added to make it redundant.  A majority of two is two, so the election now
    // needs both ballots, and either node's failure leaves the cluster unable to
    // designate an appender -- where before only one node could fail at all.  The
    // second node has made the control plane fail about twice as often as the
    // single node it was grown from, which is the opposite of what adding it was
    // for.
    //
    // The insight: a majority delivers uniqueness, and it is worth its cost only
    // where it also delivers a survivable loss.  A topology whose majority is the
    // whole topology gets no tolerance for the price -- every node's ballot is
    // required, so every node is a single point of failure -- and there
    // uniqueness is available far more cheaply, by designating one node a priori.
    // One designated node cannot disagree with itself.
    //
    // So the electorate is every node above two, and node 0 alone at one or two.
    // The threshold is not a tuning choice: one and two are exactly the sizes at
    // which a majority is the whole topology, so they are the sizes where the
    // majority costs every node's availability and returns no survivable loss.
    // A two-node cluster then elects node 0 and survives node 1's loss, which is
    // that arrangement's honest shape: the second node contributes a commit copy
    // rather than a vote, and node 0's loss is total exactly as it is for a
    // cluster of one -- no better, and no longer worse.  Uniqueness holds at every
    // size, because two disjoint sets cannot both be a majority of one set and a
    // single elector is its own majority, and the electorate is a fact of the
    // configuration, so every process counts the same one without any observation
    // entering it.
    inline int ElectorN(int nnode);

    // True when x2topo marks node NODEIDX of a topology of NNODE nodes as a voter:
    // the electorate starts as the lowest ElectorN indices.
    inline bool ElectorQ(int nodeidx, int nnode);

    // The lane WRITER sends traffic of class TCLASS on toward the txn
    // with index TXNIDX on its node, x2txn-N-TXNIDX.  Each txn takes
    // one lane per traffic class from every process, so a full lane toward one
    // txn holds back nothing addressed to another; that txn reads every one of
    // them.  Return the lane's group id.
    inline ams::GrpId PrtxnGrp(ams::ProcId writer, int txnidx, ams_Trafficclass_value_Enum tclass);

    // The lane a native-api userproc CHILD_PROC_ID writes its read requests on
    // toward the txn with index TXNIDX, which reads it.
    // Return the lane's group id.
    inline ams::GrpId UserprocPrtxnGrp(ams::ProcId child_proc_id, int txnidx);

    // The lane the txn named by ROLE delivers records to a native-api userproc
    // CHILD_PROC_ID on: that txn writes it and the child reads it.  A ring has one
    // writer, so every txn has a lane of its own toward the child, at the
    // txn's procidx.  Return the lane's group id.
    inline ams::GrpId UserprocTxnprGrp(ams::ProcId child_proc_id, ams::ProcId role);

    // The most bytes of a txn cache budget of BUDGET_BYTES that the cache's index
    // rows take from the chunks: the budget less the quarter the chunks keep however
    // large the rows grow.  Return the bytes.
    //
    // A txn keeps both of its boards mapped whole, so a byte of index rows is a byte
    // on top of the mapping, and it is paid for by a chunk the txn gives up.  Rows
    // past this figure give up no more chunks, which keeps the cache serving when
    // placeholders that cursors hang on hold most of the budget.  The txn's
    // allowance stops giving up chunks here, and x2topo reserves the txn's heap for
    // rows of this size, so the two read the one figure.  The x2topo.TxnReserve comptest
    // checks the reservation against this figure on a topology of production size.
    inline u64 TxnCacheRowMax(u64 budget_bytes);

    // The memory a gateway holds in buffers for MAXCONN connections, in MB (10^6).
    // Return the figure.
    //
    // A gateway charges 1 MiB in and 1 MiB out for each connection it accepts
    // (dmmeta.fbuf x2gw.FConn.in and out), so this is the gateway's connection term
    // of its memory reservation.  Every judge of a gateway's memory reads it here.
    // The input buffer starts at its 128 KiB reserve, but a client that sends bytes
    // with no message boundary grows it to 1 MiB before any login: the maxframe of
    // http, mqtt, nats, pg, resp and ws.  So the term charges it at 1 MiB.  The term
    // leaves out growth from a declared length before login: a kafka length prefix
    // grows the buffer to the kafka maxframe of 16 MiB, and an x2 head to the client
    // frame maximum (maxpayload plus the envelope) rounded up to a power of two, past
    // 1 MiB once that maximum passes 1 MiB.
    inline u32 GwConnMb(u32 maxconn);

    // Count one read pass or heartbeat tick of a connection's input buffer toward its return to the reserve.
    // Return CALM plus one when the pass held at most RESERVE bytes, and zero when the pass held more.
    // NBYTE is the larger of the bytes buffered when the pass began and the bytes it consumed;
    // RESERVE is the buffer's reserve.  The bytes per pass decide, whatever the frame size: a client
    // that sends more than the reserve per pass resets the count on every pass.
    inline i32 BufCalmNext(i32 calm, i64 nbyte, i32 reserve);

    // Return true when CALM passes in a row held no more than the reserve, so a drained
    // buffer that grew can return to it.  A run of eight passes or ticks shows the producer slowed
    // to at most the reserve per pass.
    inline bool BufCalmQ(i32 calm);
}

#include "include/lib_x2prot.inl.h"
