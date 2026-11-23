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
// Source: cpp/lib_http/lib_http.cpp
//

#include "include/algo.h"
#include "include/lib_http.h"

#include <unistd.h>
#include <poll.h>
#include <time.h>

void lib_http::List_curs_Next(List_curs &curs) {
    do {
        int pos = FindChar(curs.rest,',');
        curs.elem = Trimmed(pos < 0 ? curs.rest : FirstN(curs.rest,pos));
        curs.rest = pos < 0 ? strptr() : RestFrom(curs.rest,pos+1);
    } while(!ch_N(curs.elem) && ch_N(curs.rest));
}

void lib_http::List_curs_Reset(List_curs &curs, strptr list) {
    curs.rest = list;
    List_curs_Next(curs);
}

bool lib_http::List_curs_ValidQ(List_curs &curs) {
    return ch_N(curs.elem);
}

strptr &lib_http::List_curs_Access(List_curs &curs) {
    return curs.elem;
}

// Whether http list contains token
bool lib_http::ListContainsQ(strptr list, strptr token) {
    bool ret(false);
    ind_beg(lib_http::List_curs, elem, list) {
        ret = elem == token;
        if (ret) {
            break;
        }
    }ind_end;
    return ret;
}

// Get one line of the HTTP head, ending at the next LF into RESULT.  A bare LF is accepted
// (RFC 7230 3.5) and TrimmedRight strips any CR, so CRLF and bare LF decode alike.
bool lib_http::DecodeLine(strptr &buf, strptr &result) {
    i32 ind = FindChar(buf,'\n');
    bool ok = ind >= 0;
    if (ok) {
        result = TrimmedRight(FirstN(buf,ind));
        buf = RestFrom(buf,ind+1);
    }
    return ok;
}

// Decode the HTTP/1 request head in BUF, as GetMsgLen measured it, into REQUEST: the
// request line, then one header per line through SetRequestHeader, up to the empty line.
// Return false for a malformed head, a version other than HTTP/1.0 or 1.1, a header that
// SetRequestHeader refuses, or bytes after the empty line.
bool lib_http::DecodeRequest(strptr &buf, http::Request &request) {
    strptr line;
    bool ok = lib_http::DecodeLine(buf,line);
    ok = ok && ch_N(line);
    if (ok) {
        algo::StringIter it(line);
        strptr method = GetWordCharf(it);
        if (!http::Method_ReadStrptrMaybe(request.method,method)) {
            request.method = http_Method_extension_method;
            request.extension_method = method;
        }
        if (ok) {
            request.uri = GetWordCharf(it);
            request.version = GetWordCharf(it);
        }
    }
    ok = ok && (request.version == "HTTP/1.0" || request.version == "HTTP/1.1");
    u64 seen(0);
    while ((ok = ok && DecodeLine(buf,line)) && ch_N(line)) {
        i32 ind = FindChar(line,':');
        strptr rawname = ind > 0 ? FirstN(line,ind) : strptr();
        strptr name = Trimmed(rawname);
        // no whitespace is allowed around a header field name (RFC 7230 3.2.4), since a folding
        // proxy and the gateway would parse different headers; the value's OWS is trimmed
        ok = ch_N(name) > 0 && ch_N(name) == ch_N(rawname);
        if (ok) {
            strptr value = Trimmed(RestFrom(line,ind+1));
            ok = SetRequestHeader(request,name,value,seen);
        }
    }
    ok = ok && !ch_N(buf);
    return ok;
}

// Whether STR is a non-empty run of ASCII decimal digits and nothing else.
static bool AllDigitsQ(strptr str) {
    bool ret = ch_N(str) > 0;
    frep_(i,str.n_elems) {
        if (str.elems[i] < '0' || str.elems[i] > '9') {
            ret = false;
        }
    }
    return ret;
}

// Add VALUE to FIELD, a header that RFC 7230 3.2.2 lets a message repeat as a
// comma-separated list, joining it to the values of earlier lines.
static void AddListValue(algo::cstring &field, strptr value) {
    if (ch_N(field)) {
        field << ", ";
    }
    field << value;
}

// Set FIELD, a header that decides how the request is framed or who sent it, to
// VALUE.  Return FIRST, which is false when an earlier line of the message
// already carried the header, so the caller refuses the request.
static bool SetOnlyValue(algo::cstring &field, strptr value, bool first) {
    field = value;
    return first;
}

// Set FIELD, a header a message carries once, to VALUE when FIRST says no earlier
// line carried it.  A repeat is ignored.
static void SetFirstValue(algo::cstring &field, strptr value, bool first) {
    if (first) {
        field = value;
    }
}

// Add the header NAME with VALUE to REQUEST, and return false when the request
// must be refused.  SEEN holds one bit per known header that earlier lines of
// the same request set; pass 0 for the first line.  A list header that repeats
// is joined with a comma.  A repeat of a header that decides the framing or the
// sender is refused: Content-Length, Host, Authorization, Proxy-Authorization,
// Content-Type and the WebSocket key and version.  A proxy in front that read
// the other copy would see a different request.  A repeat of any other
// single-valued header is ignored, and a malformed Content-Length is refused.
// An unknown header is kept as an extension header.
bool lib_http::SetRequestHeader(http::Request &request, strptr name, strptr value, u64 &seen) {
    static_assert(http_HeaderTypeEnum_N <= 64, "SEEN holds one bit per header type");
    MakeLower(name);
    http::HeaderType h;
    bool ok = true;
    bool known = HeaderType_ReadStrptrMaybe(h,name);
    u64 bit = known ? u64(1) << value_GetEnum(h) : 0;
    bool first = !(seen & bit);
    seen |= bit;
    if (known) {
        switch (value_GetEnum(h)) {
            // general
        case http_HeaderType_cache_control: AddListValue(request.cache_control,value); break;
        case http_HeaderType_connection: AddListValue(request.connection,value); break;
        case http_HeaderType_date: SetFirstValue(request.date,value,first); break;
        case http_HeaderType_pragma: AddListValue(request.pragma,value); break;
        case http_HeaderType_trailer: AddListValue(request.trailer,value); break;
        case http_HeaderType_transfer_encoding: AddListValue(request.transfer_encoding,value); break;
        case http_HeaderType_upgrade: AddListValue(request.upgrade,value); break;
        case http_HeaderType_via: AddListValue(request.via,value); break;
        case http_HeaderType_warning: AddListValue(request.warning,value); break;
            // request
        case http_HeaderType_accept: AddListValue(request.accept,value); break;
        case http_HeaderType_accept_charset: AddListValue(request.accept_charset,value); break;
        case http_HeaderType_accept_encoding: AddListValue(request.accept_encoding,value); break;
        case http_HeaderType_accept_language: AddListValue(request.accept_language,value); break;
        case http_HeaderType_authorization: ok = SetOnlyValue(request.authorization,value,first); break;
        case http_HeaderType_expect: SetFirstValue(request.expect,value,first); break;
        case http_HeaderType_from: SetFirstValue(request.from,value,first); break;
        case http_HeaderType_host: ok = SetOnlyValue(request.host,value,first); break;
        case http_HeaderType_if_match: AddListValue(request.if_match,value); break;
        case http_HeaderType_if_modified_since: SetFirstValue(request.if_modified_since,value,first); break;
        case http_HeaderType_if_none_match: AddListValue(request.if_none_match,value); break;
        case http_HeaderType_if_range: SetFirstValue(request.if_range,value,first); break;
        case http_HeaderType_if_unmodified_since: SetFirstValue(request.if_unmodified_since,value,first); break;
        case http_HeaderType_max_forwards: SetFirstValue(request.max_forwards,value,first); break;
        case http_HeaderType_proxy_authorization: ok = SetOnlyValue(request.proxy_authorization,value,first); break;
        case http_HeaderType_range: SetFirstValue(request.range,value,first); break;
        case http_HeaderType_referer: SetFirstValue(request.referer,value,first); break;
        case http_HeaderType_te: AddListValue(request.te,value); break;
        case http_HeaderType_user_agent: SetFirstValue(request.user_agent,value,first); break;
            // entity
        case http_HeaderType_allow: AddListValue(request.allow,value); break;
        case http_HeaderType_content_encoding: AddListValue(request.content_encoding,value); break;
        case http_HeaderType_content_language: AddListValue(request.content_language,value); break;
        case http_HeaderType_content_length: ok = first && AllDigitsQ(value) && i32_ReadStrptrMaybe(request.content_length,value); break;
        case http_HeaderType_content_location: SetFirstValue(request.content_location,value,first); break;
        case http_HeaderType_content_md5: SetFirstValue(request.content_md5,value,first); break;
        case http_HeaderType_content_range: SetFirstValue(request.content_range,value,first); break;
        case http_HeaderType_content_type: ok = SetOnlyValue(request.content_type,value,first); break;
        case http_HeaderType_expires: SetFirstValue(request.expires,value,first); break;
        case http_HeaderType_last_modified: SetFirstValue(request.last_modified,value,first); break;
            // websocket
        case http_HeaderType_sec_websocket_key: ok = SetOnlyValue(request.sec_websocket_key,value,first); break;
        case http_HeaderType_sec_websocket_extensions: AddListValue(request.sec_websocket_extensions,value); break;
        case http_HeaderType_sec_websocket_protocol: AddListValue(request.sec_websocket_protocol,value); break;
        case http_HeaderType_sec_websocket_version: ok = SetOnlyValue(request.sec_websocket_version,value,first); break;
        default: ok = false; break;
        }
    }
    if (!known) {
        http::ExtensionHeader &eh = extension_header_Alloc(request);
        eh.name = name;
        eh.value = value;
    }
    return ok;
}

// Encode HTTP response
void lib_http::EncodeResponse(cstring &buf, http::Response &response) {
    buf << response.version << " " << response.status;
    buf << "\r\n";

    bool no_body = StartsWithQ(response.status,"1")
        || StartsWithQ(response.status,"204")
        || StartsWithQ(response.status,"304");

    // GENERAL HEADERS

    if (ch_N(response.cache_control)) {
        buf << "Cache-Control: " << response.cache_control << "\r\n";
    }
    if (ch_N(response.connection)) {
        buf << "Connection: " << response.connection << "\r\n";
    }
    if (ch_N(response.date)) {
        buf << "Date: " << response.date << "\r\n";
    }
    if (ch_N(response.pragma)) {
        buf << "Pragma: " << response.pragma << "\r\n";
    }
    if (ch_N(response.trailer)) {
        buf << "Trailer: " << response.trailer << "\r\n";
    }
    if (ch_N(response.transfer_encoding)) {
        buf << "Transfer-Encoding: " << response.transfer_encoding << "\r\n";
    }
    if (ch_N(response.upgrade)) {
        buf << "Upgrade: " << response.upgrade << "\r\n";
    }
    if (ch_N(response.via)) {
        buf << "Via: " << response.via << "\r\n";
    }
    if (ch_N(response.warning)) {
        buf << "Warning: " << response.warning << "\r\n";
    }

    // RESPONSE HEADERS

    if (ch_N(response.accept_ranges)) {
        buf << "Accept-Ranges: " << response.accept_ranges << "\r\n";
    }
    if (ch_N(response.age)) {
        buf << "Age: " << response.age << "\r\n";
    }
    if (ch_N(response.etag)) {
        buf << "ETag: " << response.etag << "\r\n";
    }
    if (ch_N(response.location)) {
        buf << "Location: " << response.location << "\r\n";
    }
    if (ch_N(response.proxy_authenticate)) {
        buf << "Proxy-Authenticate: " << response.proxy_authenticate << "\r\n";
    }
    if (ch_N(response.retry_after)) {
        buf << "Retry-After: " << response.retry_after << "\r\n";
    }
    if (ch_N(response.server)) {
        buf << "Server: " << response.server << "\r\n";
    }
    if (ch_N(response.vary)) {
        buf << "Vary: " << response.vary << "\r\n";
    }
    if (ch_N(response.www_authenticate)) {
        buf << "WWW-Authenticate: " << response.www_authenticate << "\r\n";
    }

    // ENTITY HEADERS

    if (ch_N(response.allow)) {
        buf << "Allow: " << response.allow << "\r\n";
    }
    if (ch_N(response.content_encoding)) {
        buf << "Content-Encoding: " << response.content_encoding << "\r\n";
    }
    if (ch_N(response.content_language)) {
        buf << "Content-Language: " << response.content_language << "\r\n";
    }
    // a body with a Transfer-Encoding states its own length, and RFC 7230 3.3.2 forbids a
    // Content-Length beside it
    if (!no_body && !ch_N(response.transfer_encoding)) {
        if (response.content_length) {
            buf << "Content-Length: " << response.content_length << "\r\n";
        } else {
            buf << "Content-Length: " << ch_N(response.body) << "\r\n";
        }
    }
    if (ch_N(response.content_location)) {
        buf << "Content-Location: " << response.content_location << "\r\n";
    }
    if (ch_N(response.content_md5)) {
        buf << "Content-MD5: " << response.content_md5 << "\r\n";
    }
    if (ch_N(response.content_range)) {
        buf << "Content-Range: " << response.content_range << "\r\n";
    }
    if (ch_N(response.content_type)) {
        buf << "Content-Type: " << response.content_type << "\r\n";
    }
    if (ch_N(response.expires)) {
        buf << "Expires: " << response.expires << "\r\n";
    }
    if (ch_N(response.last_modified)) {
        buf << "Last-Modified: " << response.last_modified << "\r\n";
    }

    // WEBSOCKET HEADERS

    if (ch_N(response.sec_websocket_accept)) {
        buf << "Sec-WebSocket-Accept: " << response.sec_websocket_accept << "\r\n";
    }
    if (ch_N(response.sec_websocket_extensions)) {
        buf << "Sec-WebSocket-Extensions: " << response.sec_websocket_extensions << "\r\n";
    }
    if (ch_N(response.sec_websocket_protocol)) {
        buf << "Sec-WebSocket-Protocol: " << response.sec_websocket_protocol << "\r\n";
    }
    if (ch_N(response.sec_websocket_version)) {
        buf << "Sec-WebSocket-Version: " << response.sec_websocket_version << "\r\n";
    }

    // OTHER EXTENSION HEADERS

    ind_beg(http::Response_extension_header_curs,h,response) {
        buf << h.name << ": " << h.value << "\r\n";
    }ind_end;
    buf << "\r\n";

    // BODY

    if (!no_body) {
        buf << response.body;
    }
}

// Whether the LF at index I of BUF ends an empty line, bare or CR-terminated.
// The two bytes before I decide it, so the search for the end of a head can
// resume at any index.
static bool EmptyLineEndQ(strptr buf, i32 i) {
    bool bare = i == 0 || buf[i-1] == '\n';
    bool cr = i >= 1 && buf[i-1] == '\r' && (i == 1 || buf[i-2] == '\n');
    return bare || cr;
}

// Return the length of the HTTP head at the start of BUF, up to and including
// the empty line that ends it, or 0 when the head has not fully arrived.
// POS is how many bytes of BUF earlier calls searched without finding the end.
// The search resumes there, so a head that arrives in many reads costs time in
// proportion to its length.  POS comes back as the bytes searched, or as 0 once
// the head is found.  Pass a POS of 0 for a buffer never measured, and reset it to 0
// after consuming bytes of BUF any other way.
i32 lib_http::GetMsgLen(strptr buf, i32 &pos) {
    i32 len(0);
    i32 i = i32_Min(pos,ch_N(buf));
    while (!len && i < ch_N(buf)) {
        i32 ind = FindChar(RestFrom(buf,i),'\n');
        if (ind < 0) {
            i = ch_N(buf);
        } else if (EmptyLineEndQ(buf,i+ind)) {
            len = i + ind + 1;
        } else {
            i += ind + 1;
        }
    }
    pos = len ? 0 : i;
    return len;
}

// Return the milliseconds of the monotonic clock.
static i64 MonoMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return i64(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

// Read up to SIZE bytes from FD into BUF once bytes arrive before DEADLINE (MonoMs); return
// the count, or 0 at the deadline, at end of file or on an error.
static int ReadBefore(algo::Fildes fd, char *buf, int size, i64 deadline) {
    int ret = 0;
    i64 left = deadline - MonoMs();
    struct pollfd pfd;
    pfd.fd = fd.value;
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (left > 0 && poll(&pfd, 1, int(left)) > 0) {
        ret = read(fd.value, buf, size);
        ret = ret > 0 ? ret : 0;
    }
    return ret;
}

// Read one request from FD into REQ, and its body into BODY, within TIMEOUT_MS for the
// whole request, so a client that stalls or trickles bytes holds a server that answers one
// connection at a time for TIMEOUT_MS at most.  Return false when the head is malformed or
// longer than 64 KiB, when the head states a body longer than MAX_BODY, when the peer
// closes before the request is whole, and at the deadline.  The caller closes the connection
// after its reply, so no request boundary has to be found.
bool lib_http::ReadRequest(algo::Fildes fd, http::Request &req, cstring &body, int max_body, int timeout_ms) {
    i64 deadline = MonoMs() + timeout_ms;
    cstring buf;
    char chunk[4096];
    int headend = -1;
    bool more = true;
    while (headend < 0 && more && ch_N(buf) < 64 * 1024) {
        int nread = ReadBefore(fd, chunk, sizeof(chunk), deadline);
        more = nread > 0;
        buf << strptr(chunk, nread);
        headend = algo::FindStr(buf, "\r\n\r\n");
    }
    bool ok = headend >= 0;
    if (ok) {
        // The blank line is part of the head the decoder reads: the decoder refuses a head
        // it has not consumed to the last byte.
        strptr head = FirstN(strptr(buf), headend + 4);
        ok = lib_http::DecodeRequest(head, req) && req.content_length <= max_body;
        body << RestFrom(strptr(buf), headend + 4);
        while (ok && ch_N(body) < req.content_length && more) {
            int nread = ReadBefore(fd, chunk, sizeof(chunk), deadline);
            more = nread > 0;
            body << strptr(chunk, nread);
        }
        ok = ok && ch_N(body) >= req.content_length;
    }
    return ok;
}

// Write RSP to FD with the version, the length and `Connection: close`, so the client
// opens a new connection for its next request.
void lib_http::WriteResponse(algo::Fildes fd, http::Response &rsp) {
    rsp.version = "HTTP/1.1";
    rsp.connection = "close";
    rsp.content_length = ch_N(rsp.body);
    cstring out;
    lib_http::EncodeResponse(out, rsp);
    int nleft = ch_N(out);
    while (nleft > 0) {
        int nwrite = write(fd.value, out.ch_elems + ch_N(out) - nleft, nleft);
        if (nwrite > 0) {
            nleft -= nwrite;
        } else {
            nleft = 0;
        }
    }
}

// Return the decoded value of the parameter NAME among the encoded parameters of QUERY,
// the part of a URI after `?`; empty when QUERY does not carry NAME.  A name is encoded as
// a value is, so `iids%5B%5D` matches `iids[]`.  A repeated parameter answers with its
// first non-empty value, so `state=&state=opened` reads as opened.
tempstr lib_http::QueryVal(strptr query, strptr name) {
    tempstr ret;
    ind_beg(algo::Sep_curs, pair, query, '&') {
        if (ret == "" && algo::UrlDecode(Pathcomp(pair, "=LL"), true) == name) {
            ret = algo::UrlDecode(Pathcomp(pair, "=LR"), true);
        }
    }ind_end;
    return ret;
}

// Return the value of the extension header NAME of REQ, compared without case, or empty
// when REQ has none.  A header the decoder knows by name has a field of its own instead.
tempstr lib_http::GetExtensionHeader(http::Request &req, strptr name) {
    tempstr ret;
    ind_beg(http::Request_extension_header_curs, eh, req) {
        if (StrEqual(eh.name, name, false)) {
            ret = eh.value;
        }
    }ind_end;
    return ret;
}
