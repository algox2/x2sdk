// Copyright (C) 2024,2026 AlgoX2 Corp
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
// Target: lib_http (lib) -- Library for HTTP support
// Exceptions: yes
// Header: include/lib_http.h
//

#include "include/gen/lib_http_gen.h"
#include "include/gen/lib_http_gen.inl.h"
#include "include/gen/http_gen.h"
#include "include/gen/http_gen.inl.h"

namespace lib_http {
    // comma-separated token list (with optional whitespace around commas)
    struct List_curs {
        typedef strptr ChildType ;
        strptr elem;
        strptr rest;
    };

    // Refuse an owning temporary, as algo::Word_curs_Reset does.
    void List_curs_Reset(List_curs &curs, algo::cstring &&list) = delete;
}

namespace lib_http { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_http/lib_http.cpp
    //
    void List_curs_Next(List_curs &curs);
    void List_curs_Reset(List_curs &curs, strptr list);
    bool List_curs_ValidQ(List_curs &curs);
    strptr &List_curs_Access(List_curs &curs);

    // Whether http list contains token
    bool ListContainsQ(strptr list, strptr token);

    // Get one line of the HTTP head, ending at the next LF into RESULT.  A bare LF is accepted
    // (RFC 7230 3.5) and TrimmedRight strips any CR, so CRLF and bare LF decode alike.
    bool DecodeLine(strptr &buf, strptr &result);

    // Decode the HTTP/1 request head in BUF, as GetMsgLen measured it, into REQUEST: the
    // request line, then one header per line through SetRequestHeader, up to the empty line.
    // Return false for a malformed head, a version other than HTTP/1.0 or 1.1, a header that
    // SetRequestHeader refuses, or bytes after the empty line.
    bool DecodeRequest(strptr &buf, http::Request &request);

    // Add the header NAME with VALUE to REQUEST, and return false when the request
    // must be refused.  SEEN holds one bit per known header that earlier lines of
    // the same request set; pass 0 for the first line.  A list header that repeats
    // is joined with a comma.  A repeat of a header that decides the framing or the
    // sender is refused: Content-Length, Host, Authorization, Proxy-Authorization,
    // Content-Type and the WebSocket key and version.  A proxy in front that read
    // the other copy would see a different request.  A repeat of any other
    // single-valued header is ignored, and a malformed Content-Length is refused.
    // An unknown header is kept as an extension header.
    bool SetRequestHeader(http::Request &request, strptr name, strptr value, u64 &seen);

    // True when NAME is a header name: one or more token bytes of RFC 7230 3.2.6.
    bool HeaderNameQ(algo::strptr name);

    // True when VALUE may stand as a header value or in the status line: it holds no
    // control byte other than tab.  A CR or LF would end the line and start a header
    // of the sender's choice.
    bool HeaderValueQ(algo::strptr value);

    // Encode HTTP response RESPONSE into BUF.  Each header goes through PrintHeader, and a
    // status line with a control byte becomes a 500.
    void EncodeResponse(cstring &buf, http::Response &response);

    // Return the length of the HTTP head at the start of BUF, up to and including
    // the empty line that ends it, or 0 when the head has not fully arrived.
    // POS is how many bytes of BUF earlier calls searched without finding the end.
    // The search resumes there, so a head that arrives in many reads costs time in
    // proportion to its length.  POS comes back as the bytes searched, or as 0 once
    // the head is found.  Pass a POS of 0 for a buffer never measured, and reset it to 0
    // after consuming bytes of BUF any other way.
    i32 GetMsgLen(strptr buf, i32 &pos);

    // Read one request from FD into REQ, and its body into BODY, within TIMEOUT_MS for the
    // whole request, so a client that stalls or trickles bytes holds a server that answers one
    // connection at a time for TIMEOUT_MS at most.  Return false when the head is malformed or
    // longer than 64 KiB, when the head states a body longer than MAX_BODY, when the peer
    // closes before the request is whole, and at the deadline.  The caller closes the connection
    // after its reply, so no request boundary has to be found.
    bool ReadRequest(algo::Fildes fd, http::Request &req, cstring &body, int max_body, int timeout_ms);

    // Write RSP to FD with the version, the length and `Connection: close`, so the client
    // opens a new connection for its next request.
    void WriteResponse(algo::Fildes fd, http::Response &rsp);

    // Return the decoded value of the parameter NAME among the encoded parameters of QUERY,
    // the part of a URI after `?`; empty when QUERY does not carry NAME.  A name is encoded as
    // a value is, so `iids%5B%5D` matches `iids[]`.  A repeated parameter answers with its
    // first non-empty value, so `state=&state=opened` reads as opened.
    tempstr QueryVal(strptr query, strptr name);

    // Return the value of the extension header NAME of REQ, compared without case, or empty
    // when REQ has none.  A header the decoder knows by name has a field of its own instead.
    tempstr GetExtensionHeader(http::Request &req, strptr name);

    // Return the value of the header NAME of REQ, compared without case, whether the decoder
    // keeps it in a field of its own or as an extension header, or empty when REQ has none.
    // An extension header the request repeats answers its values joined by commas in the
    // order they came, as SigV4 signs it.  Content-Length prints as its number, 0 for a
    // request that gave none.
    tempstr GetRequestHeader(http::Request &req, strptr name);
}
