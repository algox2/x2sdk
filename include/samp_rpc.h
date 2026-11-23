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
// Target: samp_rpc (exe) -- Sample request/reply service: an account service over a request and a reply stream
// Exceptions: yes
// Header: include/samp_rpc.h
//

#include "include/gen/samp_rpc_gen.h"
#include "include/gen/samp_rpc_gen.inl.h"

namespace samp_rpc { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/samp_rpc/samp_rpc.cpp
    //

    // Take the answer MSG to the open of one of the client's two streams, in either order.  The
    // reply stream is read from its end, below which no reply to this call can land.  The call
    // goes out once both are open.  After a lost connection a second answer for the reply stream
    // asks nothing new, and one for the request stream carries the new write handle.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg); // dmmeta.dispatch_msg:samp_rpc.In/x2.GUOpenStreamResponseMsg

    // A record MSG of the reply stream.  The reply naming this client and nonce answers the
    // call: print it and end the run.
    // void In_Txnmsg(x2::Txnmsg &msg); // dmmeta.dispatch_msg:samp_rpc.In/x2.Txnmsg

    // The gateway answers a publish only to refuse it, with the reason in MSG, and a refused
    // call gets no reply, so end the run.
    // void In_GUAckMsg(x2::GUAckMsg &msg); // dmmeta.dispatch_msg:samp_rpc.In/x2.GUAckMsg

    // Entry point: set up the service or the client, connect, and run MainLoop.  The service
    // runs until its userproc ends and publishes trace counters as metrics; the client runs until
    // its reply arrives or -timeout.
    // void Main(); // dmmeta.main:samp_rpc
}
