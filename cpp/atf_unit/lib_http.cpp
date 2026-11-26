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
// Target: atf_unit (exe) -- Unit tests (see unittest table)
// Exceptions: yes
// Source: cpp/atf_unit/lib_http.cpp -- Unit tests for lib_http
//

#include "include/algo.h"
#include "include/atf_unit.h"
#include "include/lib_http.h"
#include <sys/socket.h>
#include <unistd.h>
#include <time.h>

// Measure the HTTP head at the start of IN in one call, and again over each
// prefix of IN in turn with the scan position carried from one prefix to the
// next.  Check that the two agree, and return the length.
static i32 HeadLen(strptr in) {
    i32 pos(0);
    i32 len = lib_http::GetMsgLen(in,pos);
    i32 scan(0);
    i32 trickled(0);
    for (i32 n = 0; n <= ch_N(in) && !trickled; n++) {
        trickled = lib_http::GetMsgLen(FirstN(in,n),scan);
    }
    vrfyeq_(trickled,len);
    return len;
}

// Measure heads that end in each way RFC 7230 3.5 admits, and heads that have
// not fully arrived, and check each length.
void atf_unit::unittest_lib_http_MsgLen() {
    vrfyeq_(HeadLen("GET / HTTP/1.1\r\nHost: x\r\n\r\n"),27);
    vrfyeq_(HeadLen("GET / HTTP/1.1\nHost: x\n\n"),24);           // bare LF
    vrfyeq_(HeadLen("GET / HTTP/1.1\r\nHost: x\n\r\n"),26);       // mixed
    vrfyeq_(HeadLen("GET / HTTP/1.1\r\n\r\nbody"),18);            // the body is not counted
    vrfyeq_(HeadLen("\r\n"),2);                                   // an empty first line
    vrfyeq_(HeadLen("\n"),1);
    vrfyeq_(HeadLen("GET / HTTP/1.1\r\nHost: x\r\n"),0);          // no empty line yet
    vrfyeq_(HeadLen("GET / HTTP/1.1\r\nHost: x\r\n\r"),0);
    vrfyeq_(HeadLen("GET / HTTP/1.1\r\nX: \r\r\n"),0);            // a CR inside a line ends nothing
    vrfyeq_(HeadLen(""),0);
}

// Measure a 1 MB head fed one byte at a time, and check that the scan resumes
// where the last read stopped:
// 1. Feed a request line and one 1 MB header a byte at a time.
// 2. Check that only the last byte completes the head.
// 3. Check that the scan position returns to 0 once the head is found.
// Rescanning from byte 0 on each call takes ~10^12 steps here and times out.
void atf_unit::unittest_lib_http_TrickleCost() {
    algo::cstring head;
    head << "GET / HTTP/1.1\r\nX-Pad: ";
    frep_(i,1000000) {
        head << 'a';
    }
    head << "\r\n\r\n";
    i32 pos(0);
    i32 n_found(0);
    i32 len(0);
    for (i32 n = 1; n <= ch_N(head); n++) {
        len = lib_http::GetMsgLen(FirstN(strptr(head),n),pos);
        n_found += len > 0;
    }
    vrfyeq_(n_found,1);
    vrfyeq_(len,i32(ch_N(head)));
    vrfyeq_(pos,0);
}

// Decode REQUEST_TEXT, a whole head, into REQ and return whether it decoded.
static bool Decode(strptr request_text, http::Request &req) {
    algo::tempstr copy(request_text);
    strptr in(copy);
    return lib_http::DecodeRequest(in,req);
}

// Decode requests that repeat a header, and check that a repeated list header
// is joined with a comma, a repeated framing or identity header is refused, and
// a repeat of another single-valued header keeps the first value.
void atf_unit::unittest_lib_http_DuplicateHeader() {
    http::Request req;
    vrfy_(Decode("POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\n",req));
    vrfyeq_(req.content_length,5);
    http::Request cl;
    vrfy_(!Decode("POST / HTTP/1.1\r\nContent-Length: 0\r\nContent-Length: 5\r\n\r\n",cl));
    http::Request same;
    vrfy_(!Decode("POST / HTTP/1.1\r\nContent-Length: 5\r\ncontent-length: 5\r\n\r\n",same));
    http::Request host;
    vrfy_(!Decode("GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n",host));
    http::Request auth;
    vrfy_(!Decode("GET / HTTP/1.1\r\nAuthorization: a\r\nAuthorization: b\r\n\r\n",auth));
    http::Request ctype;
    vrfy_(!Decode("POST / HTTP/1.1\r\nContent-Type: a\r\nContent-Type: b\r\n\r\n",ctype));
    // a repeat of a header that decides neither framing nor sender keeps the first value
    http::Request agent;
    vrfy_(Decode("GET / HTTP/1.1\r\nUser-Agent: a\r\nUser-Agent: b\r\n\r\n",agent));
    vrfyeq_(strptr(agent.user_agent),strptr("a"));
    http::Request accept;
    vrfy_(Decode("GET / HTTP/1.1\r\nAccept: a\r\nAccept: b\r\n\r\n",accept));
    vrfyeq_(strptr(accept.accept),strptr("a, b"));
    http::Request ext;
    vrfy_(Decode("GET / HTTP/1.1\r\nX-A: 1\r\nX-A: 2\r\n\r\n",ext));
    vrfyeq_(i32(extension_header_N(ext)),2);
}

// Write TEXT into one end of a socket pair, keep that end open unless CLOSE, and read a
// request from the other end with a 64-byte body cap and a 300 ms limit.  Return whether
// ReadRequest took the request, and in MS how long it took.
static bool ReadPair(strptr text, bool close_writer, cstring &body, i64 &ms) {
    int sv[2];
    vrfy_(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    vrfy_(write(sv[1], text.elems, elems_N(text)) == elems_N(text));
    if (close_writer) {
        close(sv[1]);
    }
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    http::Request req;
    bool ok = lib_http::ReadRequest(algo::Fildes(sv[0]), req, body, 64, 300);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    ms = (i64(t1.tv_sec) - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
    close(sv[0]);
    if (!close_writer) {
        close(sv[1]);
    }
    return ok;
}

// Read requests from a socket pair, and check that a whole request is taken with its body,
// and that a body the head states but the client never sends ends at the limit, a body
// over the cap is refused at once, and a peer that closes before the body is whole is
// refused rather than answered with a short body.
void atf_unit::unittest_lib_http_ReadRequest() {
    cstring body;
    i64 ms = 0;
    vrfy_(ReadPair("POST / HTTP/1.1\r\nContent-Length: 3\r\n\r\nabc", false, body, ms));
    vrfyeq_(strptr(body), strptr("abc"));
    cstring stalled;
    vrfy_(!ReadPair("GET / HTTP/1.1\r\nContent-Length: 10\r\n\r\n", false, stalled, ms));
    vrfy_(ms >= 250 && ms < 2000);
    cstring big;
    vrfy_(!ReadPair("POST / HTTP/1.1\r\nContent-Length: 65\r\n\r\n", false, big, ms));
    vrfy_(ms < 250);
    cstring cut;
    vrfy_(!ReadPair("POST / HTTP/1.1\r\nContent-Length: 10\r\n\r\nab", true, cut, ms));
    vrfy_(ms < 250);
}

// Check that QueryVal decodes a parameter, answers a repeated one with its first non-empty
// value, and answers empty for a name the query does not carry.
void atf_unit::unittest_lib_http_QueryVal() {
    vrfyeq_(strptr(lib_http::QueryVal("a=1&b=x%20y", "b")), strptr("x y"));
    vrfyeq_(strptr(lib_http::QueryVal("state=&state=opened", "state")), strptr("opened"));
    vrfyeq_(strptr(lib_http::QueryVal("state=closed&state=opened", "state")), strptr("closed"));
    vrfyeq_(strptr(lib_http::QueryVal("a=1", "b")), strptr(""));
}

// -----------------------------------------------------------------------------

// Return the head of encoded response TEXT: everything before the empty line.
static tempstr ResponseHead(strptr text) {
    int idx = algo::FindStr(text, "\r\n\r\n");
    return tempstr(idx >= 0 ? algo::FirstN(text, idx) : text);
}

// Set every string field of a response, one at a time, to a value carrying CR LF and a
// header of its own, and check that no encoded head carries that header.
// 1. For each field id, set the field to the value; skip an id the response lacks.
// 2. Encode the response; check that its head holds no X-Evil line.
// 3. Add an extension header with CR LF in its value; check the same.
// 4. Encode a Location with no control byte; check that it still goes out.
void atf_unit::unittest_lib_http_HeaderInject() {
    strptr evil("a\r\nX-Evil: 1");
    int nset = 0;
    frep_(i, http_FieldIdEnum_N) {
        http::FieldId fieldid;
        fieldid.value = i;
        http::Response rsp;
        rsp.version = "HTTP/1.1";
        rsp.status = "200 OK";
        if (http::Response_ReadFieldMaybe(rsp, value_ToCstr(fieldid), evil)) {
            nset++;
            cstring buf;
            lib_http::EncodeResponse(buf, rsp);
            vrfy(FindStr(ResponseHead(buf), "X-Evil") < 0, tempstr() << "atf_unit.header_inject" << Keyval("field", value_ToCstr(fieldid)));
        }
    }
    vrfy_(nset > 20);
    http::Response rsp;
    rsp.version = "HTTP/1.1";
    rsp.status = "302 Found";
    http::ExtensionHeader &eh = extension_header_Alloc(rsp);
    eh.name = "X-Note";
    eh.value = evil;
    rsp.location = "/doc?q=dmmeta.ns";
    cstring buf;
    lib_http::EncodeResponse(buf, rsp);
    vrfy_(FindStr(ResponseHead(buf), "X-Evil") < 0);
    vrfy_(FindStr(buf, "Location: /doc?q=dmmeta.ns\r\n") >= 0);
}
