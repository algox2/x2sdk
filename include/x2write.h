// Copyright (C) 2024,2026 AlgoX2 Corp
// Copyright (C) 2024 AlgoRND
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
// Header: include/x2write.h
//

#include "include/gen/x2write_gen.h"
#include "include/gen/x2write_gen.inl.h"
#include "include/lib_netio.h"
#include "include/lib_netio.inl.h"
#include "include/lib_ams.h"
#include "include/gen/x2_gen.h"
#include "include/gen/x2_gen.inl.h"
#include "include/lib_ams.h"
#include "include/gen/dev_gen.h"
#include "include/lib_x2prot.h"
#include "include/lib_x2cli.h"

namespace x2write { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/x2write/layout.cpp -- Openacr layouts: load -layout, register a layout, encode a message by it
    //

    // Return the canonical text of LAYOUT, which its id hashes: the gendb.msg row, then each
    // field row in ascending key order, each ended by a newline.
    tempstr GetLayoutText(x2write::FLayout &layout);

    // Load the layouts of the file -layout names, sort each one's fields by key, and compute
    // each id.  A line that is neither a gendb.msg nor a gendb.msgfield row stops x2write with
    // the reason.  The file may hold a whole tree's rows, so a layout is judged only when a
    // line uses it (GetLayoutWhy).
    void LoadLayout();

    // Return why LAYOUT cannot lay out an app's message, or empty when it can: its gendb.msg
    // row frames the message by ams.MsgHeader (lib_x2prot::OpenacrMsgMaybe) and each field
    // lies inside it (lib_x2prot::OpenacrFieldMaybe).
    tempstr GetLayoutWhy(x2write::FLayout &layout);

    // Encode the ssim message LINE, <ctype>  <field>:<value> ..., into BODY by the layout
    // -layout gives its ctype, and return that layout, or NULL with ERR saying why the line
    // does not encode.  BODY is framed by an ams.MsgHeader whose type is the layout's and
    // whose length is the message's own; a field the line omits is zero.  A varlen field with
    // no end field runs to the message's end, so a line fills at most one.
    x2write::FLayout *EncodeOpenacr(algo::strptr line, algo::ByteAry &body, algo::cstring &err);

    // -------------------------------------------------------------------
    // cpp/x2write/main.cpp
    //
    x2::RequestId NextRequestId();

    // Tear down every source of further work and end the main loop.  A non-empty ERR is
    // printed and exits nonzero.  Outstanding closes stay on the backlog for
    // ReportUnconfirmedClose to name, which leaves DoneQ unsatisfiable, so the exit is
    // requested outright.
    void ReqExit(algo::strptr err);

    // True once input is exhausted and every stream this client opened is closed for writing.
    // The gateway acks a close only after all pubs from this connection reached the txn, so an
    // empty backlog is the safe point to tear down.  Durability still needs a read-back.
    // With -payload:metric there is no stream: the client is done when the gateway has handled
    // every metric line (lib_x2cli::MetricSettledQ), so a definition it refuses is heard first.
    bool DoneQ();

    // exit if needed
    void ExitMaybe();

    // Print once the type number of each layout this run stored, or why the office gave none,
    // as its registration settles (lib_x2cli h_appmsg).  With -payload:openacr, start reading
    // the input once every layout has settled (StartInput).  A refusal fails the run.
    void AppmsgCb();

    // Read the schema -avsc names for -payload:avro, and keep its decoder and id.  The id
    // comes from the canonical text, as -payload:avsc computes it, so the same file registers
    // the same id.
    void LoadAvsc();

    // Input is exhausted: ask the gateway to close every opened stream for writing.  Each
    // UGCloseStreamMsg is answered with a GUCloseStreamMsg once the stream's pubs have drained
    // to the txn.  The stream joins zd_stream_close until then, one record per close, so an
    // arriving close retires the stream it names.
    void CloseStreams();

    // Report every close that x2write sent and the gateway never confirmed, and fail the run.
    // Call after MainLoop, when no further close can arrive.  The confirmation is the only
    // evidence that the records got past the gateway, so a run ending with one outstanding
    // must not report ordinary completion.
    void ReportUnconfirmedClose();

    // True when the payload frames its messages with a newline.
    bool DelimitedQ();

    // Find the message at the read cursor of FDIN's input and report it through in_BindMsg,
    // which bounds every length: a bin message is the bytes held, up to max_batch_size; a trafmsg
    // message is a frame whose length its ams::MsgHeader names, refused below the header and
    // above the buffer, with x2write.badframe saying why; a delimited message is a line with its
    // newline, a line that fills the buffer ends it with EMSGSIZE, and a last line with no
    // newline ends at end of input.
    //     (user-implemented function, prototype is in amc-generated header)
    // void in_ScanMsg(x2write::FFdin& fdin); // dmmeta.ffunc:x2write.FFdin.in.ScanMsg
    void PubMsg(strptr msg);

    // Publish the input messages in hand, in order, while every stream is open on a connected
    // gateway and every connection's out buffer has room.  FConn.out drains to the socket
    // asynchronously, so pausing here bounds the buffer and lets an input file larger than
    // memory stream through; without the gate out_WriteReserve grows FConn.out past 2GB and
    // overflows its i32 index.  Every complete message in the input buffer goes in one pass,
    // so a burst of small lines reaches the gateway in one write and its produces queue
    // together, which lets the gateway pack them into one record.  The step re-fires each
    // main-loop pass.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_fdin_read_Step(); // dmmeta.fstep:x2write.FDb.cd_fdin_read

    // input eof
    // void cd_fdin_eof_Step(); // dmmeta.fstep:x2write.FDb.cd_fdin_eof

    // app handler: stream opened.  Record the write handle and the seqno to publish from.
    // stream_id is the handle the open returned: the real id for an append open, or the
    // ephemeral id (lane axis filled) for a lane open.  end_seq is the stream eof at open
    // time, the first seqno this client publishes, and x2write numbers strictly in sequence
    // from there, so the gateway ignores a duplicate and rejects a gap.  A stream already
    // held answers again when its gateway went away and lib_x2cli reopened it; the handle is
    // the new session's and the seqno is the cluster's count now.
    // The two counts can disagree, and that is a hole: records formatted into the dead
    // gateway connection's out buffer were numbered here and never reached a sequencer, and
    // the input cannot rewind.  Resuming at the cluster's count would make the stream read as
    // contiguous with no reject naming the gap, so a cluster that holds less than this client
    // sent ends the run.  The test detects a hole and does not prove its absence.  In lane
    // mode the eof counts every writer's records, so a second writer covers this client's hole;
    // a lane handle's seqno is per-connection, so a lane resume says what it cannot confirm
    // and leaves the judgment to whoever reads the stream back.
    // void In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg); // dmmeta.dispatch_msg:x2write.In/x2.GUOpenStreamResponseMsg

    // Open the input, once the streams are open and, with -payload:openacr, once every layout
    // has its type number or a refusal.  -payload:metric opens no stream, so its
    // input opens at the first login (AuthOkCb).  The input is opened once.
    void StartInput();
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUEndRequestMsg(x2::GUEndRequestMsg&); // dmmeta.dispatch_msg:x2write.In/x2.GUEndRequestMsg

    // Gateway ack handler for a sequenced publish.  An accepted write carries no ack, so a
    // GUAckMsg means rejection.  Future_seqno, Bad_stream_identifier and
    // Unsupported_operation are unrecoverable: the write was dropped and the producer cannot
    // stay in sequence.  Duplicate_seqno counts as success, for older peers that still send it.
    // void In_GUAckMsg(x2::GUAckMsg &msg); // dmmeta.dispatch_msg:x2write.In/x2.GUAckMsg

    // A stream this client held was closed.  Only userreq is x2write's own close completing,
    // and only it retires the stream it names.  Any other reason (preempted, revoked, deleted,
    // partclose) means the gateway took the write role, which lib_x2cli reported as
    // stream_closed; lib_x2cli then refuses every later publish, so x2write ends with exit
    // code 1 because the unsent and in-flight records did not land.
    // void In_GUCloseStreamMsg(x2::GUCloseStreamMsg &msg); // dmmeta.dispatch_msg:x2write.In/x2.GUCloseStreamMsg

    // A sync answer MSG: STREAM's records end at the eof it states.  A stream that ends at 0
    // has nothing to wait for (every input line was ignored) and is committed at once.
    // Otherwise an eof watch reports how far the stream is committed, and the stream is done
    // when that reaches the eof.
    // void In_GUSyncMsg(x2::GUSyncMsg &msg); // dmmeta.dispatch_msg:x2write.In/x2.GUSyncMsg

    // An eof report MSG of a stream waiting for its commit: the stream is committed once the
    // eof held at the cluster's acklevel reaches the eof the sync answered.  The first report
    // can predate the last write, which the comparison against the synced eof rules out.
    // void In_GUEofMsg(x2::GUEofMsg &msg); // dmmeta.dispatch_msg:x2write.In/x2.GUEofMsg

    // Open the streams -stream names through the library, which places each on the gateway
    // that the policy in -gw names and answers each open here on the connection that carries it.
    void SendOpenStream();
    void ProgressReport();

    // Main routine
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:x2write

    // -------------------------------------------------------------------
    // cpp/x2write/pub.cpp
    //

    // Publish record DATA as a bare x2.Seqmsg on the current round-robin stream.  The
    // stream's next_id is a SeqmsgId cursor (ephemeral write handle plus seqno) seeded at open
    // from the stream eof, and Postincr hands the gateway this seqno and advances the cursor,
    // so writes arrive strictly in sequence and the gateway can reject a duplicate or a gap.
    // Acceptance returns no ack; read the stream back at an ack level to confirm.  Input
    // reading begins after the open completes, so the conn and stream list are ready here.
    // With payload:seqmsg, DATA already is a complete x2.Seqmsg and goes out verbatim with the
    // caller's stream_id and seqno, bypassing the cursor, so a test can drive an
    // out-of-sequence publish.
    void PubWrite(algo::ByteAry &data);
}
