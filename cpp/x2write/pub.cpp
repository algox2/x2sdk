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
// Target: x2write (exe) -- X2 - Write client
// Exceptions: yes
// Source: cpp/x2write/pub.cpp
//

#include "include/algo.h"
#include "include/x2write.h"

// Publish record DATA as a bare x2.Seqmsg on the current round-robin stream.  The
// stream's next_id is a SeqmsgId cursor (ephemeral write handle plus seqno) seeded at open
// from the stream eof, and Postincr hands the gateway this seqno and advances the cursor,
// so writes arrive strictly in sequence and the gateway can reject a duplicate or a gap.
// Acceptance returns no ack; read the stream back at an ack level to confirm.  Input
// reading begins after the open completes, so the conn and stream list are ready here.
// With payload:seqmsg, DATA already is a complete x2.Seqmsg and goes out verbatim with the
// caller's stream_id and seqno, bypassing the cursor, so a test can drive an
// out-of-sequence publish.
void x2write::PubWrite(algo::ByteAry &data) {
    _db.report.tot_msgs++;
    if (_db.cmdline.payload == command_x2write_payload_seqmsg) {
        x2::Seqmsg &seqmsg = *(x2::Seqmsg*)data.ary_elems;
        lib_x2cli::FConn *conn = lib_x2cli::StreamConn(seqmsg.stream_id);
        vrfy(conn, tempstr() << "x2write.gw_lost" << Keyval("stream_id", seqmsg.stream_id) << Keyval("comment", "the connection carrying the stream is gone"));
        lib_x2cli::PubWrite(*conn, seqmsg.stream_id, ary_Getary(data));
        _db.report.tot_batch++;
        _db.report.tot_bytes += data.ary_n;
    } else {
        x2write::FStream &stream = *x2write::cd_stream_RotateFirst();
        // the stream's own connection: the library placed it on the gateway the policy named
        lib_x2cli::FConn *conn = lib_x2cli::StreamConn(stream.next_id.stream_id);
        vrfy(conn, tempstr() << "x2write.gw_lost" << Keyval("name", stream.name) << Keyval("comment", "the connection carrying the stream is gone"));
        // DATA aliases _db.msgbuf, so assemble the Seqmsg in its own buffer
        algo::ByteAry seqbuf;
        lib_x2cli::PublishSeqmsg(*conn, seqbuf, lib_x2cli::Postincr(stream.next_id), (ams::MsgHeader*)data.ary_elems);
        _db.report.tot_batch++;
        _db.report.tot_bytes += seqbuf.ary_n;
    }
}
