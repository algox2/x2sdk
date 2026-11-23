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
// Target: x2cdc (exe) -- X2 - Change data capture: a Postgres log into an x2 stream
// Exceptions: yes
// Header: include/x2cdc.h
//

#include "include/gen/x2cdc_gen.h"
#include "include/gen/x2cdc_gen.inl.h"

namespace x2cdc { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/x2cdc/pg.cpp
    //

    // The newest srcpos row read back at -acklevel is safe in x2: raise the position
    // the source may release, and tell the source when it is connected.  This is the
    // one position the slot hears as flushed: a position merely published would let
    // Postgres recycle log that a lost connection kept out of the stream.
    void PgConfirm();

    // Connect to the source and start replication at LSN, the position the stream holds
    // through; zero starts at the slot's confirmed position.  A missing slot is created.
    void PgStart(u64 lsn);

    // Close the replication connection, telling the source the final flushed
    // position first.
    void PgStop();

    // -------------------------------------------------------------------
    // cpp/x2cdc/x2cdc.cpp
    //

    // Return the next request id this client stamps on a request, advancing the
    // counter.
    x2::RequestId NextRequestId();

    // Report COMMENT as the reason the run cannot continue, and leave the main loop
    // with a non-zero exit.  A restart resumes from the stream.
    void Fail(algo::strptr comment);

    // Publish one x2.SsimMsg with verb VERB carrying the tuple text DATA at the
    // stream's next position, so the stream holds rows in publish order.
    void PublishRow(x2::SsimVerb verb, algo::strptr data);

    // Publish SRCPOS, the end of a source transaction.  A reader applies the rows
    // before it once its position is past the previous srcpos row's.
    void PublishSrcpos(x2::CdcSrcpos &srcpos);

    // The table named TABLE, created on first sight.
    x2cdc::FRel &GetRel(algo::strptr table);

    // Record RELID as the source relation oid of REL.  The index is keyed by this
    // field, so the row leaves it and rejoins; another table holding the oid loses it.
    void SetRelid(x2cdc::FRel &rel, u32 relid);

    // Inbound dispatch
    // Output of the stream create.  The reply's status footer (x2rest.Cmdstat) says
    // whether it succeeded, and a refusal ends the run with its stderr text.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUCmdOutputMsg(x2::GUCmdOutputMsg &msg); // dmmeta.dispatch_msg:x2cdc.In/x2.GUCmdOutputMsg

    // The append open's response: the stream id, the write handle and first seq of the
    // next publish, and the stream's eof.
    // void In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg); // dmmeta.dispatch_msg:x2cdc.In/x2.GUOpenStreamResponseMsg

    // The gateway finished a request.  A create is followed by the append open; an
    // open that answered no stream ends the run; an answered open starts the
    // read-back, and an empty stream resumes at once.
    // void In_GUEndRequestMsg(x2::GUEndRequestMsg &msg); // dmmeta.dispatch_msg:x2cdc.In/x2.GUEndRequestMsg

    // A record of the read-back.  Take each message at its position; reaching the
    // open's eof resumes the source.
    // void In_Txnmsg(x2::Txnmsg &msg); // dmmeta.dispatch_msg:x2cdc.In/x2.Txnmsg

    // A publish the gateway refused.  Any refusal but a duplicate leaves the stream
    // behind the source, so the run ends.
    // void In_GUAckMsg(x2::GUAckMsg &msg); // dmmeta.dispatch_msg:x2cdc.In/x2.GUAckMsg

    // The stream was taken away (preempted or deleted), so the run can no longer write
    // it and ends.
    // void In_GUCloseStreamMsg(x2::GUCloseStreamMsg &msg); // dmmeta.dispatch_msg:x2cdc.In/x2.GUCloseStreamMsg
    // void Main(); // dmmeta.main:x2cdc
}
