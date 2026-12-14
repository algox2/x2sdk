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

// True when NAME is a header name: one or more token bytes of RFC 7230 3.2.6.
bool lib_http::HeaderNameQ(algo::strptr name) {
    bool ret = elems_N(name) > 0;
    frep_(i, elems_N(name)) {
        char c = name[i];
        ret = ret && (algo_lib::IdentCharQ(c) || (c != 0 && strchr("!#$%&'*+-.^`|~", c) != NULL));
    }
    return ret;
}

// True when VALUE may stand as a header value or in the status line: it holds no
// control byte other than tab.  A CR or LF would end the line and start a header
// of the sender's choice.
bool lib_http::HeaderValueQ(algo::strptr value) {
    bool ret = true;
    frep_(i, elems_N(value)) {
        u8 c = u8(value[i]);
        ret = ret && (c >= 0x20 || c == '\t') && c != 0x7f;
    }
    return ret;
}

// Append header line NAME: VALUE to BUF when VALUE is set.  Every header of a
// response passes here; a name or value that HeaderNameQ or HeaderValueQ refuses
// is left out, so no response field adds a line its writer did not mean.
static void PrintHeader(cstring &buf, algo::strptr name, algo::strptr value) {
    if (elems_N(value) > 0 && lib_http::HeaderNameQ(name) && lib_http::HeaderValueQ(value)) {
        buf << name << ": " << value << "\r\n";
    }
}

// Encode HTTP response RESPONSE into BUF.  Each header goes through PrintHeader, and a
// status line with a control byte becomes a 500.
void lib_http::EncodeResponse(cstring &buf, http::Response &response) {
    bool status_ok = HeaderValueQ(response.version) && HeaderValueQ(response.status);
    if (status_ok) {
        buf << response.version << " " << response.status;
    } else {
        buf << "HTTP/1.1 500 Internal Server Error";
    }
    buf << "\r\n";

    bool no_body = StartsWithQ(response.status,"1")
        || StartsWithQ(response.status,"204")
        || StartsWithQ(response.status,"304");

    // GENERAL HEADERS

    PrintHeader(buf, "Cache-Control", response.cache_control);
    PrintHeader(buf, "Connection", response.connection);
    PrintHeader(buf, "Date", response.date);
    PrintHeader(buf, "Pragma", response.pragma);
    PrintHeader(buf, "Trailer", response.trailer);
    PrintHeader(buf, "Transfer-Encoding", response.transfer_encoding);
    PrintHeader(buf, "Upgrade", response.upgrade);
    PrintHeader(buf, "Via", response.via);
    PrintHeader(buf, "Warning", response.warning);

    // RESPONSE HEADERS

    PrintHeader(buf, "Accept-Ranges", response.accept_ranges);
    PrintHeader(buf, "Age", response.age);
    PrintHeader(buf, "ETag", response.etag);
    PrintHeader(buf, "Location", response.location);
    PrintHeader(buf, "Proxy-Authenticate", response.proxy_authenticate);
    PrintHeader(buf, "Retry-After", response.retry_after);
    PrintHeader(buf, "Server", response.server);
    PrintHeader(buf, "Vary", response.vary);
    PrintHeader(buf, "WWW-Authenticate", response.www_authenticate);

    // ENTITY HEADERS

    PrintHeader(buf, "Allow", response.allow);
    PrintHeader(buf, "Content-Encoding", response.content_encoding);
    PrintHeader(buf, "Content-Language", response.content_language);
    // a body with a Transfer-Encoding states its own length, and RFC 7230 3.3.2 forbids a
    // Content-Length beside it
    if (!no_body && !ch_N(response.transfer_encoding)) {
        if (response.content_length) {
            buf << "Content-Length: " << response.content_length << "\r\n";
        } else {
            buf << "Content-Length: " << ch_N(response.body) << "\r\n";
        }
    }
    PrintHeader(buf, "Content-Location", response.content_location);
    PrintHeader(buf, "Content-MD5", response.content_md5);
    PrintHeader(buf, "Content-Range", response.content_range);
    PrintHeader(buf, "Content-Type", response.content_type);
    PrintHeader(buf, "Expires", response.expires);
    PrintHeader(buf, "Last-Modified", response.last_modified);

    // WEBSOCKET HEADERS

    PrintHeader(buf, "Sec-WebSocket-Accept", response.sec_websocket_accept);
    PrintHeader(buf, "Sec-WebSocket-Extensions", response.sec_websocket_extensions);
    PrintHeader(buf, "Sec-WebSocket-Protocol", response.sec_websocket_protocol);
    PrintHeader(buf, "Sec-WebSocket-Version", response.sec_websocket_version);

    // OTHER EXTENSION HEADERS

    ind_beg(http::Response_extension_header_curs,h,response) {
        PrintHeader(buf, h.name, h.value);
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

// Return the value of the header NAME of REQ, compared without case, whether the decoder
// keeps it in a field of its own or as an extension header, or empty when REQ has none.
// An extension header the request repeats answers its values joined by commas in the
// order they came, as SigV4 signs it.  Content-Length prints as its number, 0 for a
// request that gave none.
tempstr lib_http::GetRequestHeader(http::Request &req, strptr name) {
    tempstr lname(name);
    MakeLower(lname);
    http::HeaderType h;
    tempstr ret;
    if (!HeaderType_ReadStrptrMaybe(h, lname)) {
        int n = 0;
        ind_beg(http::Request_extension_header_curs, eh, req) {
            if (StrEqual(eh.name, lname, false)) {
                ret << (n > 0 ? "," : "") << eh.value;
                n++;
            }
        }ind_end;
    } else {
        switch (value_GetEnum(h)) {
        case http_HeaderType_cache_control: ret = req.cache_control; break;
        case http_HeaderType_connection: ret = req.connection; break;
        case http_HeaderType_date: ret = req.date; break;
        case http_HeaderType_pragma: ret = req.pragma; break;
        case http_HeaderType_trailer: ret = req.trailer; break;
        case http_HeaderType_transfer_encoding: ret = req.transfer_encoding; break;
        case http_HeaderType_upgrade: ret = req.upgrade; break;
        case http_HeaderType_via: ret = req.via; break;
        case http_HeaderType_warning: ret = req.warning; break;
        case http_HeaderType_accept: ret = req.accept; break;
        case http_HeaderType_accept_charset: ret = req.accept_charset; break;
        case http_HeaderType_accept_encoding: ret = req.accept_encoding; break;
        case http_HeaderType_accept_language: ret = req.accept_language; break;
        case http_HeaderType_authorization: ret = req.authorization; break;
        case http_HeaderType_expect: ret = req.expect; break;
        case http_HeaderType_from: ret = req.from; break;
        case http_HeaderType_host: ret = req.host; break;
        case http_HeaderType_if_match: ret = req.if_match; break;
        case http_HeaderType_if_modified_since: ret = req.if_modified_since; break;
        case http_HeaderType_if_none_match: ret = req.if_none_match; break;
        case http_HeaderType_if_range: ret = req.if_range; break;
        case http_HeaderType_if_unmodified_since: ret = req.if_unmodified_since; break;
        case http_HeaderType_max_forwards: ret = req.max_forwards; break;
        case http_HeaderType_proxy_authorization: ret = req.proxy_authorization; break;
        case http_HeaderType_range: ret = req.range; break;
        case http_HeaderType_referer: ret = req.referer; break;
        case http_HeaderType_te: ret = req.te; break;
        case http_HeaderType_user_agent: ret = req.user_agent; break;
        case http_HeaderType_allow: ret = req.allow; break;
        case http_HeaderType_content_encoding: ret = req.content_encoding; break;
        case http_HeaderType_content_language: ret = req.content_language; break;
        case http_HeaderType_content_length: ret << req.content_length; break;
        case http_HeaderType_content_location: ret = req.content_location; break;
        case http_HeaderType_content_md5: ret = req.content_md5; break;
        case http_HeaderType_content_range: ret = req.content_range; break;
        case http_HeaderType_content_type: ret = req.content_type; break;
        case http_HeaderType_expires: ret = req.expires; break;
        case http_HeaderType_last_modified: ret = req.last_modified; break;
        case http_HeaderType_sec_websocket_key: ret = req.sec_websocket_key; break;
        case http_HeaderType_sec_websocket_extensions: ret = req.sec_websocket_extensions; break;
        case http_HeaderType_sec_websocket_protocol: ret = req.sec_websocket_protocol; break;
        case http_HeaderType_sec_websocket_version: ret = req.sec_websocket_version; break;
        default: break;
        }
    }
    return ret;
}
