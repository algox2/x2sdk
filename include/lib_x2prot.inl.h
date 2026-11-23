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
// Header: include/lib_x2prot.inl.h
//

#pragma once

// Return the message a keyed index reads off PAYLOAD: the message that an
// x2.ResponseMsg envelope wraps, or PAYLOAD itself.  The office answers a request
// on /sys/req with an envelope that names the request and carries the answer, and
// the row inside it is what the key names.
inline ams::MsgHeader &lib_x2prot::UnwrapResponse(ams::MsgHeader &payload) {
    x2::ResponseMsg *response = x2::ResponseMsg_Castdown(payload);
    ams::MsgHeader *inner = response ? x2::payload_Get(*response) : NULL;
    return inner ? *inner : payload;
}

// Return whether PROC_ID names a module: a static proc of the topology.  A
// user or ext proc is dynamic, and its row can outlive its process.
inline bool lib_x2prot::ModuleQ(ams::ProcId proc_id) {
    ams::Proctype pt = ams::proctype_Get(proc_id);
    return pt != ams_Proctype_user && pt != ams_Proctype_ext;
}

// Number of positions TXNMSG spans on each axis it occupies: its nmsg, read as
// one for a record that states none.  A record carries one or more messages,
// and every position a reader advances over a record advances by this.
inline u32 lib_x2prot::TxnmsgSpan(x2::Txnmsg &txnmsg) {
    return u32_Max(1, txnmsg.nmsg);
}

// The first message TXNMSG carries, or NULL when it carries none.  For a reader
// of a record whose payload is one message by construction -- a lane message
// wrapping its PubMsg, a header-only stub, a key query's answer that the store cut
// to the message holding the key, a record a Kafka fetch queued -- directly or
// through lib_x2::StripTxnmsg and FindKeyedMsg.  Every other reader walks
// Txnmsg_payload_curs, since a batch carries several, and taking the first of
// several drops the rest without a diagnostic.
inline ams::MsgHeader *lib_x2prot::TxnmsgFirst(x2::Txnmsg &txnmsg) {
    return TxnmsgMsg(txnmsg, 0);
}

// Return the index of the txn, among NTXN per node, that the topology starts
// partition PART on, on every node of a cluster of NSUP nodes: PART divided by
// NSUP, modulo NTXN, and 0 when either count is not positive.  Partition P is
// homed on node P mod NSUP, so the partitions one node homes are P, P + NSUP,
// P + 2 NSUP and so on, and dividing by NSUP deals them to consecutive txns of
// that node, which then sequence them in parallel.  Dealing by PART mod NTXN
// would put every partition a node homes on one txn whenever NTXN equals NSUP.
// A handover moves a partition off this start (the xpctl rows are the map).
inline i32 lib_x2prot::PartTxnIdx(u64 part, i32 nsup, i32 ntxn) {
    return nsup > 0 && ntxn > 0 ? i32((part / u64(nsup)) % u64(ntxn)) : 0;
}

// Return the multicast address of the group with serial SERIAL in the topology
// whose id is TOPOID: 238.<topoid>.<serial>, a serial being the group's place in
// the order the topology's groups were given addresses.  The /8 belongs to this
// scheme alone, the second octet keeps topologies apart, and the low 16 bits
// leave one topology room for 64K groups.
inline u32 lib_x2prot::McgrpIpv4(u32 topoid, u32 serial) {
    return u32(238) << 24 | topoid << 16 | serial;
}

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
inline int lib_x2prot::ElectorN(int nnode) {
    int total = i32_Max(nnode, 1);
    return total <= 2 ? 1 : total;
}

// True when x2topo marks node NODEIDX of a topology of NNODE nodes as a voter:
// the electorate starts as the lowest ElectorN indices.
inline bool lib_x2prot::ElectorQ(int nodeidx, int nnode) {
    return nodeidx < lib_x2prot::ElectorN(nnode);
}

// The lane WRITER sends traffic of class TCLASS on toward the txn
// with index TXNIDX on its node, x2txn-N-TXNIDX.  Each txn takes
// one lane per traffic class from every process, so a full lane toward one
// txn holds back nothing addressed to another; that txn reads every one of
// them.  Return the lane's group id.
inline ams::GrpId lib_x2prot::PrtxnGrp(ams::ProcId writer, int txnidx, ams_Trafficclass_value_Enum tclass) {
    return ams::GrpId(writer, ams::Grptype(ams_Grptype_prtxn), u8(txnidx * ams_Trafficclass_value_Enum_N + tclass));
}

// The lane a native-api userproc CHILD_PROC_ID writes its read requests on
// toward the txn with index TXNIDX, which reads it.
// Return the lane's group id.
inline ams::GrpId lib_x2prot::UserprocPrtxnGrp(ams::ProcId child_proc_id, int txnidx) {
    return lib_x2prot::PrtxnGrp(child_proc_id, txnidx, ams_Trafficclass_value_data);
}

// The lane the txn named by ROLE delivers records to a native-api userproc
// CHILD_PROC_ID on: that txn writes it and the child reads it.  A ring has one
// writer, so every txn has a lane of its own toward the child, at the
// txn's procidx.  Return the lane's group id.
inline ams::GrpId lib_x2prot::UserprocTxnprGrp(ams::ProcId child_proc_id, ams::ProcId role) {
    return ams::GrpId(child_proc_id, ams::Grptype(ams_Grptype_txnpr), u8(procidx_Get(role)));
}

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
inline u64 lib_x2prot::TxnCacheRowMax(u64 budget_bytes) {
    return budget_bytes - budget_bytes / 4;
}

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
inline u32 lib_x2prot::GwConnMb(u32 maxconn) {
    return u32(u64(maxconn) * (1048576 + 1048576) / 1000000);
}

// Count one read pass or heartbeat tick of a connection's input buffer toward its return to the reserve.
// Return CALM plus one when the pass held at most RESERVE bytes, and zero when the pass held more.
// NBYTE is the larger of the bytes buffered when the pass began and the bytes it consumed;
// RESERVE is the buffer's reserve.  The bytes per pass decide, whatever the frame size: a client
// that sends more than the reserve per pass resets the count on every pass.
inline i32 lib_x2prot::BufCalmNext(i32 calm, i64 nbyte, i32 reserve) {
    return nbyte > i64(reserve) ? 0 : i32_Min(calm + 1, 1000);
}

// Return true when CALM passes in a row held no more than the reserve, so a drained
// buffer that grew can return to it.  A run of eight passes or ticks shows the producer slowed
// to at most the reserve per pass.
inline bool lib_x2prot::BufCalmQ(i32 calm) {
    return calm >= 8;
}
