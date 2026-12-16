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
// Target: lib_curl (lib) -- covers curl_easy
// Exceptions: yes
// Header: include/lib_curl.h
//

#include "include/gen/lib_curl_gen.h"
#include "include/gen/lib_curl_gen.inl.h"

namespace lib_curl { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib/lib_curl.cpp
    //

    // Whether lib_curl can send a request whose method is METHOD.  A caller that
    // takes the method from outside checks it here first, since a call with any
    // other method is refused by an exception.
    bool KnownMethodQ(strptr method);

    // ----------------- Public API -----------------
    // Perform the request synchronously.  Throws on transport failure; returns true
    // once a response arrived, whatever its HTTP status.  Read out_resp.code for
    // the outcome.
    bool Curl(lib_curl::FRequest &req, lib_curl::FResponse &out_resp);

    // Return the value of header NAME of RESP, matched without case and trimmed, or empty when
    // the answer has none.  The first such line of the last head answers: a status line starts a
    // head, so an interim 100 Continue or a followed redirect never answers, and trailers count
    // as the last head's.  The value points into RESP.
    strptr GetHeader(lib_curl::FResponse &resp, strptr name);
    tempstr PrintCurlResp(lib_curl::FResponse &resp, bool nodate = false);

    // Take the easy handle of CALL, which a delete frees, off the multi handle that holds
    // it, and release it with its lists and files: curl holds the call's response by
    // address and would write into freed memory at the next byte of the exchange.  A call
    // whose exchange ended holds no handle.
    //     (user-implemented function, prototype is in amc-generated header)
    // void easy_Cleanup(lib_curl::FCall &call); // dmmeta.ffunc:lib_curl.FCall.easy.Cleanup

    // Start CALL's exchange and return at once.  The done hook fires when the
    // response is complete or the transport gave up, reads resp and err, and
    // disposes of the row.  CALL must stay in place until then, because curl holds
    // the body by address.
    void CurlBegin(lib_curl::FCall &call);

    // Take every call off zd_call_data.  A call's response gains bytes as they
    // arrive, and the done hook reads the whole body, so a program that waits for
    // the hook has nothing to do here.  A program that sends the body on as it
    // arrives replaces this step with its own, through an alias of the list.
    //     (user-implemented function, prototype is in amc-generated header)
    // void zd_call_data_Step(); // dmmeta.fstep:lib_curl.FDb.zd_call_data

    // Start CALL's exchange and return at once, for a program without an event loop.
    // The exchange moves only inside CurlWait, which runs every started exchange, so
    // several started ones run at the same time.  CALL must stay in place until it
    // ends, because curl holds it by address.
    void CurlStart(lib_curl::FCall &call);

    // Move every exchange that CurlStart started, settle the ones that end, then wait up
    // to TIMEOUT_MS for a socket to be ready.  A caller that waits for a time of its own
    // calls this, so the exchanges in flight keep moving meanwhile.
    void CurlRun(int timeout_ms);

    // Run every exchange that CurlStart started until CALL's ends.  Read call.resp, and
    // call.err for a transport failure.  A call that is not active returns at once.
    void CurlWait(lib_curl::FCall &call);

    // Stop the run when ENDPOINT, the value of the flag FLAG, names a host other than
    // a loopback address: 127.0.0.1, ::1 or localhost.  An -endpoint sends a tool's
    // calls, its credentials among them, to a local fake, so a run that names another
    // host stops before its first call.  An endpoint that passes also unsets every
    // proxy variable curl reads (http_proxy, https_proxy, HTTP_PROXY, HTTPS_PROXY,
    // ALL_PROXY, all_proxy) in the process environment: curl would send a loopback
    // call to the proxy, and a child process inherits the environment, so the rule
    // holds through every process of the run.  An empty ENDPOINT passes and
    // keeps the proxies.
    void CheckEndpoint(strptr flag, strptr endpoint);

    // Return the url that a call to URL goes to with ENDPOINT, a local fake: URL itself
    // when ENDPOINT is empty or URL is no https url, and else ENDPOINT, a slash, and URL
    // without its https://, so one fake serves every host and tells them apart by the
    // first path component.
    tempstr GetEndpointUrl(strptr endpoint, strptr url);
}
