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
// Target: lib_x2cli (lib) -- Client library for connecting to X2
// Exceptions: yes
// Header: include/lib_x2cli.inl.h
//

#pragma once

// True while the app has stopped taking input.  A client between connections
// answers false: the hold is a property of the conn that carries it, and a
// freshly made conn starts idle until the app states what it wants.
inline bool lib_x2cli::ReadHeldQ() {
    return _db.cur_conn && _db.cur_conn->readstate == lib_x2cli_ReadState_value_held;
}

// True while the library holds an open request the app made (OpenStream).  The
// library sends such a request again after a lost connection, so an app that
// opens from its auth hook opens only while this is false.  The schema loader's
// open of /sys/schema is the library's own and does not count.
inline bool lib_x2cli::OpenHeldQ() {
    return ind_open_N() > (_db.c_schema_open ? 1 : 0);
}

// True while the app holds a metric subscription (SubscribeMetric), which the
// library sends to one gateway of each node of the set.
inline bool lib_x2cli::MsubQ() {
    return ch_N(_db.msub.regx) > 0;
}

// Return the stream HANDLE names.  A lane open answers with a write handle whose
// lane axis is the issuing node, so two gateways answer one lane open with two
// handles, and the stream's id is the handle with that lane taken off.  Every
// other handle is the stream's id itself.
inline x2::StreamId lib_x2cli::HandleStream(x2::StreamId handle) {
    return lib_x2prot::EphemeralQ(handle) ? lib_x2prot::StripEphemeralId(handle) : handle;
}

// True when stream OS is open on the gateway it is attached to and on no other.
// Only then may the app publish on it: a close still draining on another
// gateway would otherwise race the records sent here, and the cluster's count
// would come up short of what the stream sent.
inline bool lib_x2cli::StreamSettledQ(lib_x2cli::FOpenstream &os) {
    lib_x2cli::FGwstream *gwstream = zd_gwstream_First(os);
    return zd_gwstream_N(os) == 1 && gwstream->p_gw == os.p_gw;
}

// True while the app's sync of stream OS waits to go out: the app owes it, it
// is out on no connection, and the client still holds the write role that it
// waits for.  The app made the sync before any close it owes on OS, since Sync
// refuses a sync while a close is owed, so that close goes out behind it
// (StreamResend, CloseStream).
inline bool lib_x2cli::SyncWaitQ(lib_x2cli::FOpenstream &os) {
    return os.sync_req && !os.sync_out && os.role_write;
}

// Return the grant CONN holds on the partition of STREAM_ID, or NULL when no
// publish to that partition has gone out on CONN.
inline lib_x2cli::FPubcredit *lib_x2cli::PubcreditFind(lib_x2cli::FConn &conn, x2::StreamId stream_id) {
    return ind_pubcredit_Find(conn, x2::PartOf(stream_id));
}

// TRUE when a publish of NBYTE wire bytes to the partition of STREAM_ID fits
// under the grant the gateway on CONN holds for it, or when the connection holds
// no grant there.  A publish that does not fit would overdraw the grant, and the
// gateway would then read nothing more from CONN, so the connection's other
// partitions would wait too.  FALSE is the partition's congestion as this
// connection sees it, and it lasts until the gateway hands earlier publishes on
// to the partition's appender.  A publish made anyway is still sent.
//
// A publish larger than the grant's first limit also answers TRUE.  A window
// holds the largest publish the gateway takes, so no limit would ever admit
// such a publish, and a client waiting for one would wait forever.  Sent, it
// is refused as too large, and the client hears why.
inline bool lib_x2cli::PubRoomQ(lib_x2cli::FConn &conn, x2::StreamId stream_id, u64 nbyte) {
    lib_x2cli::FPubcredit *pubcredit = PubcreditFind(conn, stream_id);
    return !pubcredit || pubcredit->nbyte + nbyte <= pubcredit->maxbyte || nbyte > pubcredit->window;
}
