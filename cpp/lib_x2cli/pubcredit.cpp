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
// Source: cpp/lib_x2cli/pubcredit.cpp
//
// Pubcredit a gateway grants this client, per connection and partition.  One connection
// carries publishes to many streams, and a gateway that stopped reading it for one held
// partition would stop them all, so the gateway grants each connection a byte limit per
// partition that it promises to read whatever else is queued.  The library asks at connect
// and the gateway grants on each partition the connection opens for writing.  The library
// counts every publish it sends, reports each time the count reaches the limit, and answers
// PubRoomQ, so an app can hold back the streams of a congested partition and keep
// publishing the rest.

#include "include/algo.h"
#include "include/lib_x2cli.h"

// Tell the gateway on CONN that this client ran out of PUBCREDIT at the count it has sent,
// unless it already did under the current limit.  The gateway answers with a new limit once
// it has let go of that count.
static void PubAsk(lib_x2cli::FConn &conn, lib_x2cli::FPubcredit &pubcredit) {
    if (pubcredit.askbyte <= pubcredit.maxbyte) {
        pubcredit.askbyte = pubcredit.maxbyte + 1;
        algo::ByteAry buf;
        lib_x2cli::UGPubcreditMsg_FmtByteAry(buf, pubcredit.stream_id, pubcredit.nbyte);
        lib_x2cli::SendMsg(conn, ary_Getary(buf));
    }
}

// Write MSG, a formatted publish to the partition of STREAM_ID, to CONN, and count its bytes
// against CONN's pubcredit there.  Every native publish goes through here, because the
// gateway counts every publish it reads on a granted partition and the two counts must
// agree.  A publish after which another of its size would not fit under the limit tells the
// gateway, ahead of the publish, that the library ran out, with the count; one report is
// sent per limit.  A partition with no grant counts nothing, and a client whose pubcredit is
// off (Cmdline.pubcredit) counts nothing at all.
// Return false, writing and counting nothing, when the client no longer holds the stream's
// write role (WriteRoleQ; WriteRefused reports it) or when MSG is an app message whose
// registered layout has no type number yet (lib_x2cli::AppmsgOut).  Otherwise return true.
bool lib_x2cli::PubWrite(lib_x2cli::FConn &conn, x2::StreamId stream_id, algo::memptr msg) {
    bool role = WriteRoleQ(stream_id);
    // a message of a layout with no number yet would go out under the app's own number, so the
    // publish waits for the app to see the layout settle
    bool numbered = role && lib_x2cli::AppmsgOut(msg, false);
    bool ret = role && numbered;
    if (!role) {
        WriteRefused(stream_id);
    } else if (!numbered) {
        tempstr line;
        line << _db.cmdline.procname<<".appmsg_unsettled"
             <<Keyval("stream_id",stream_id)
             <<Keyval("comment","a message's layout has no type number on the cluster yet; wait for h_appmsg");
        PolicyReport(line, false, "");
    }
    lib_x2cli::FPubcredit *pubcredit = ret && _db.cmdline.pubcredit ? PubcreditFind(conn, stream_id) : NULL;
    if (pubcredit) {
        pubcredit->nbyte += msg.n_elems;
        if (pubcredit->nbyte + msg.n_elems > pubcredit->maxbyte) {
            PubAsk(conn, *pubcredit);
        }
    }
    if (ret) {
        // the app's messages leave with the cluster's type numbers
        lib_x2cli::AppmsgOut(msg, true);
        lib_x2cli::out_WriteReserve(conn, msg.elems, msg.n_elems);
        lib_x2cli::ConnRoomSync(conn);
    }
    return ret;
}

// Report that the app is waiting on CONN's pubcredit for the partition of STREAM_ID,
// because PubRoomQ said its next publish does not fit.  Call it each time the app decides
// to wait.  The report goes out once per limit, and the gateway answers it with a limit that
// admits any one publish once it has let go of everything this client had sent, so the wait
// ends with a GUPubcreditMsg on CONN.  A partition with no grant sends nothing.
void lib_x2cli::PubStall(lib_x2cli::FConn &conn, x2::StreamId stream_id) {
    lib_x2cli::FPubcredit *pubcredit = PubcreditFind(conn, stream_id);
    if (pubcredit) {
        PubAsk(conn, *pubcredit);
    }
}

// Take the gateway's grant MSG for the connection it arrived on.  The first grant on a
// partition comes ahead of the answer to the connection's write open there, so it makes the
// credit with nothing counted, and that first limit is one window.  The limit only rises, so
// a grant overtaken by a later one changes nothing.
void lib_x2cli::In_GUPubcreditMsg(x2::GUPubcreditMsg &msg) {
    lib_x2cli::FConn &conn = *_db.cur_conn;
    lib_x2cli::FPubcredit *pubcredit = PubcreditFind(conn, msg.stream_id);
    if (!pubcredit) {
        pubcredit = &pubcredit_Alloc();
        pubcredit->p_conn = &conn;
        pubcredit->stream_id = x2::PartOf(msg.stream_id);
        pubcredit->window = msg.maxbyte;
        vrfy(pubcredit_XrefMaybe(*pubcredit), algo_lib::_db.errtext);
    }
    pubcredit->maxbyte = u64_Max(pubcredit->maxbyte, msg.maxbyte);
    lib_x2cli::WriteWakeCredit(*pubcredit);
    lib_x2cli::Wake();
}
