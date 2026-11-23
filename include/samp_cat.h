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
// Target: samp_cat (exe) -- Sample app: copy one stream to another verbatim, restartable from eof
// Exceptions: yes
// Header: include/samp_cat.h
//

#include "include/gen/samp_cat_gen.h"
#include "include/gen/samp_cat_gen.inl.h"

namespace samp_cat { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/samp_cat/samp_cat.cpp
    //

    // Drain the pending FIFO to the output on the proc's own schedule, in strict FIFO order so
    // the output equals the input.  Emit only every flush_stride-th step, and move at most
    // flush_batch messages per step (0 means all).  In bridge mode WriteMsg returns false when
    // the output shm is out of budget; the message stays at the head, the next step retries, and
    // the non-empty FIFO keeps MainLoop alive.  In stdio mode EmitMsg prints each message as text.
    //     (user-implemented function, prototype is in amc-generated header)
    // void zd_flush_Step(); // dmmeta.fstep:samp_cat.FDb.zd_flush

    // native-api mode
    // Allocate the next request id for protocol messages.
    x2::RequestId NextRequestId();

    // Open-stream responses arrive in open order: /out first, then /in.  /out seeds the publish
    // cursor and resume point, then opens /in.  /in fetches from that point.
    //
    // A verbatim copy resumes at the committed eof M, since M messages out means M read and the
    // output stream is the snapshot.  A filter shortens the output, so M no longer names an
    // input position and the resume point is the beginning.  Replaying is correct because the
    // same input through the same regx yields the same output sequence: a resent message carries
    // its earlier seq, and the gateway's eof rule rejects it as a duplicate.
    //
    // The resume point is offered to the range as the position an unstated left endpoint means,
    // so a -in naming a window overrides it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg); // dmmeta.dispatch_msg:samp_cat.In/x2.GUOpenStreamResponseMsg

    // The gateway ends a request once it has nothing left to deliver, after dispatching the
    // records it produced.  So the input fetch's end means the whole window is on zd_input or
    // already copied, and the cat exits once the queue drains.  An open request's end needs no
    // action, since the fetch is issued from the open response.
    // void In_GUEndRequestMsg(x2::GUEndRequestMsg &msg); // dmmeta.dispatch_msg:samp_cat.In/x2.GUEndRequestMsg

    // Queue each message of fetched record MSG of the input on zd_input in arrival order, for
    // the step to copy.  The library dispatches a whole run of records in one call, so the copy
    // and its freeze happen in the step, one loop turn at a time.
    // void In_Txnmsg(x2::Txnmsg &msg); // dmmeta.dispatch_msg:samp_cat.In/x2.Txnmsg

    // Copy the queued input to /out, oldest first, each message as the next sequenced publish.
    // Postincr advances the cursor seeded at /out.eof, so writes arrive in sequence.  A message
    // the -inc filter refuses is taken and dropped.
    //
    // The txn delivers a backlog in runs that the library dispatches in one call, so a freeze
    // per message inside that call would hold one loop turn for seconds, with no metric and no
    // heartbeat.  The freeze models a slow loop, so this step takes at most one freeze per pass
    // and ends the pass with it.
    //
    // Messages still queued after a pass hold the read (lib_x2cli::ReadPause), so the queue
    // grows by at most the window the txn was granted; the step releases the hold once the queue
    // drains.  The copy waits while /out has no connection to publish on.
    // void zd_input_Step(); // dmmeta.fstep:samp_cat.FDb.zd_input

    // The gateway sends a GUAckMsg only to reject a publish.  Duplicate_seqno is idempotent (the
    // seq already landed, harmless on a restart overlap); any other reject is unrecoverable, so
    // exit and let the userproc be restarted.
    // void In_GUAckMsg(x2::GUAckMsg &msg); // dmmeta.dispatch_msg:samp_cat.In/x2.GUAckMsg

    // Userproc entry point.  With -out set, run as a native-api client (restart-safe sequenced
    // copy); otherwise run the lib_ams bridge/stdio copier.  MainLoop drives the mode until the
    // proc is killed (native-api) or the input drains and the FIFO empties (bridge/stdio).
    // void Main(); // dmmeta.main:samp_cat
}
