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
// Target: x2s3 (exe) -- X2 - S3 export client
// Exceptions: yes
// Header: include/x2s3.h
//

#include "include/gen/x2s3_gen.h"
#include "include/gen/x2s3_gen.inl.h"

namespace x2s3 { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/x2s3/x2s3.cpp
    //

    // Next outbound request id, monotonic within this process.
    x2::RequestId NextRequestId();

    // Ask S3 for the next page of the bucket's unfinished multipart uploads.  The query
    // names no prefix (lib_x2s3::UploadListQuery), and one listing per process serves every
    // stream, so a start costs the bucket's upload pages once.
    void SweepPage();

    // Let BATCH's object go to S3 once BATCH is the oldest of its stream, and start
    // the manifest PUT past BATCH once its object is at its key, or BATCH sealed
    // with none.  A batch whose upload is held goes on taking records.
    void BatchEval(x2s3::FBatch &batch);

    // A waiting stream's deadline has passed, so it takes its next step, read off
    // the stream.  Every branch must either end the wait or push the deadline
    // forward, or the stream comes back due unchanged forever.
    //     (user-implemented function, prototype is in amc-generated header)
    // void bh_fetch_retry_Step(); // dmmeta.fstep:x2s3.FDb.bh_fetch_retry

    // Re-open the stream this error names.  A refused fetch is most often the
    // gateway's own doing, so the stream needs its open acked again; its read
    // position, hold and filling object stand.  A refusal that keeps coming escalates
    // on its own, which is where giving up the hold becomes warranted.  An error
    // naming no fetch belongs to an open or a cut, and both retry on their own.
    // void In_GUErrorMsg(x2::GUErrorMsg &msg); // dmmeta.dispatch_msg:x2s3.In/x2.GUErrorMsg

    // Resolve one matched stream's fetch window and get it reading: from its
    // manifest the first time this process sees the stream, from the position it has
    // read to afterwards.  A second answer for a stream already reading is ignored,
    // so overlapping patterns never double-fetch.
    // void In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg); // dmmeta.dispatch_msg:x2s3.In/x2.GUOpenStreamResponseMsg

    // Take one record delivered by the gateway into its stream's current object,
    // opening an object if the stream has none and sealing it once it crosses a
    // batch trigger.  The record is used only when its stream is being read and its
    // position is the one that stream expects next; any other record is counted and
    // dropped.  One with no payload occupies its position without being written.
    // void In_Txnmsg(x2::Txnmsg &msg); // dmmeta.dispatch_msg:x2s3.In/x2.Txnmsg

    // Handle SIGUSR1: exit MainLoop immediately; the manifest only advances past a
    // confirmed upload, so nothing unconfirmed is lost.  SIGTERM and SIGINT are the
    // platform's stop request and lib_x2 answers them for every process.
    void Sig(int signum);
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:x2s3
}
