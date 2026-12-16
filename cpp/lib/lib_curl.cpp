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
// Source: cpp/lib/lib_curl.cpp
//
// Three ways to make an HTTP request: Curl() returns when the exchange is over;
// CurlBegin() returns at once and fires the call's done hook when the response
// arrives through the event loop; CurlStart() returns at once, and CurlWait() runs
// every started exchange until one ends, for a program without an event loop.
// All build the handle through CurlSetopt.

#include "include/algo.h"
#include "include/algo.h"
#include "include/lib_curl.h"
#include <curl/curl.h>

// -----------------------------------------------------------------------------
#define curl_vrfy_(res)                                                 \
    do {                                                                \
        CURLcode res_copy(res);                                         \
        vrfy(res_copy==CURLE_OK,tempstr()<<(#res)<<": "<<curl_easy_strerror(res_copy)); \
    } while (0)

#define curl_vrfy_rc(res, opt, val, strname)                            \
    do {                                                                \
        CURLcode res_copy(res);                                         \
        vrfy(res_copy==CURLE_OK,tempstr()<<(#res)<<": "<<curl_easy_strerror(res_copy)); \
        strname<<(opt) << " = \"" << (val)<<"\""<<eol;                  \
    } while (0)


// -----------------------------------------------------------------------------
// ---- write callback (accumulate body) ----
static size_t WriteCb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    // auto* out = static_cast<std::string*>(userdata);
    // out->append(ptr, size * nmemb);
    // return size * nmemb;
    vrfy_(userdata);
    lib_curl::FResponse &resp = *(lib_curl::FResponse *)userdata;
    strptr chunk(ptr,size*nmemb);
    resp.body << chunk;
    return size*nmemb;
}
// -----------------------------------------------------------------------------
// Write callback of an asynchronous exchange: append the bytes curl received to
// the response body of the call USERDATA names, and put the call on
// zd_call_data so a program that streams the body learns that it grew.  A body that
// would pass req.max_body ends the exchange with lib_curl.body_too_big in call.err.
static size_t CallWriteCb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    vrfy_(userdata);
    lib_curl::FCall &call = *(lib_curl::FCall *)userdata;
    u64 n = u64(size) * u64(nmemb);
    bool fits = call.req.max_body == 0 || u64(ch_N(call.resp.body)) + n <= call.req.max_body;
    if (fits) {
        call.resp.body << strptr(ptr, i32(n));
        lib_curl::zd_call_data_Insert(call);
    } else {
        call.err = tempstr() << "lib_curl.body_too_big" << Keyval("max_body", call.req.max_body)
                             << Keyval("url", call.req.url);
    }
    return fits ? size*nmemb : 0;
}

// -----------------------------------------------------------------------------
// Write callback of a request with an outfile: append the bytes curl received to
// the file of the response USERDATA names.  A short write aborts the exchange.
static size_t FileWriteCb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    vrfy_(userdata);
    lib_curl::FResponse &resp = *(lib_curl::FResponse *)userdata;
    bool ok = algo::WriteFile(resp.out_fd.fd, (u8*)ptr, i64(size*nmemb));
    return ok ? size*nmemb : 0;
}

// -----------------------------------------------------------------------------
// Read callback of a request with an infile: fill BUF with the next bytes of the file
// of the response USERDATA names, and return their count, 0 at its end.
static size_t FileReadCb(char* buf, size_t size, size_t nitems, void* userdata) {
    vrfy_(userdata);
    lib_curl::FResponse &resp = *(lib_curl::FResponse *)userdata;
    ssize_t n = read(resp.in_fd.fd.value, buf, size*nitems);
    return n < 0 ? CURL_READFUNC_ABORT : size_t(n);
}

// -----------------------------------------------------------------------------
// Close the files that RESP held for its exchange, once the exchange is over.
static void CloseFile(lib_curl::FResponse &resp) {
    algo::Refurbish(resp.in_fd);
    algo::Refurbish(resp.out_fd);
}

// -----------------------------------------------------------------------------
// Curl header calback function, also called for status line
static size_t HeaderCb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    vrfy_(userdata);
    lib_curl::FResponse &resp = *(lib_curl::FResponse *)userdata;
    strptr chunk(ptr,size*nmemb);
    tempstr header(chunk);
    header = tempstr()<<Trimmed(header);
    if (header!=""){
        // Parse header for status etc
        // Parse reason phrase (HTTP/<v> <code> <reason>)
        headers_Alloc(resp)=header;

        if (algo::StartsWithQ(header, "HTTP/")){
            resp.status_line=header;
            u16_ReadStrptrMaybe(resp.code,Trimmed(Pathcomp(header," LR LL")));
            resp.reason = algo::Trimmed(Pathcomp(header," LR LR"));
        } else if (algo::StartsWithQ(header, "Content-Type")){ // Parse Content-Type: <type>; <??>
            resp.content_type=Trimmed(Pathcomp(header,":LR;LL"));
        }
    }
    return size*nmemb;
}

// Whether lib_curl can send a request whose method is METHOD.  A caller that
// takes the method from outside checks it here first, since a call with any
// other method is refused by an exception.
bool lib_curl::KnownMethodQ(strptr method) {
    return method == "GET" || method == "HEAD" || method == "POST" || method == "PUT" || method == "PATCH" || method == "DELETE";
}

// -----------------------------------------------------------------------------
// Apply req.connect of REQ to the easy handle CURL and return the connect-to list the exchange
// owns, NULL when connect is empty; the caller frees it at the end.  An entry with an empty
// host and port matches the URL's, so the exchange dials req.connect while TLS, the
// certificate check and the Host header keep the URL's host.  OUT_RESP takes the curlrc line.
static struct curl_slist *ConnectToSetopt(CURL *curl, lib_curl::FRequest &req, lib_curl::FResponse &out_resp){
    struct curl_slist *ret = NULL;
    if (req.connect != "") {
        tempstr entry;
        entry << "::" << req.connect;
        ret = curl_slist_append(ret, Zeroterm(entry));
        curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_CONNECT_TO, ret),"connect-to",entry,out_resp.curlrc);
    }
    return ret;
}

// -----------------------------------------------------------------------------
// Apply REQ to the easy handle CURL and return the header list the exchange
// owns; the caller frees it at the end.  OUT_RESP is the sink for the reply.
static struct curl_slist *CurlSetopt(CURL *curl, lib_curl::FRequest &req, lib_curl::FResponse &out_resp){
    vrfy(lib_curl::KnownMethodQ(req.method), tempstr()<<"lib_curl.bad_method"<<Keyval("method",req.method));

    // Set Headers
    struct curl_slist* hdrs=NULL;
    // the curlrc text names a body larger than a page instead of holding a copy of
    // it, since an upload may be gigabytes
    tempstr data_brkt("\"");
    ind_beg(lib_curl::FRequest_headers_curs,header,req){
        if (header=="Content-Type: application/json"){
            data_brkt="";
        }
        hdrs = curl_slist_append(hdrs, Zeroterm(header));
        out_resp.curlrc<<"header = \""<<header<<"\""<<eol;
    }ind_end;

    // Core options
    curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_URL,Zeroterm(req.url)),"url",req.url,out_resp.curlrc);
    curl_vrfy_(curl_easy_setopt(curl, CURLOPT_HTTPHEADER,hdrs));
    curl_vrfy_(curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &WriteCb));
    curl_vrfy_(curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out_resp));
    curl_vrfy_(curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, &HeaderCb));
    curl_vrfy_(curl_easy_setopt(curl, CURLOPT_HEADERDATA, &out_resp));
    curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_USERAGENT, "lib_curl/1.0"),"user-agent","lib_curl/1.0",out_resp.curlrc);
    // libcurl sends no Authorization header to a redirect's host, so a presigned
    // download url carries the signature alone, as that host requires
    if (req.follow) {
        curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L),"location",1,out_resp.curlrc);
    }

    // TLS (secure by default)
    i64 host_tls=req.insecure_tls ? 0L : 2L;
    i64 peer_tls=req.insecure_tls ? 0L : 1L;
    curl_vrfy_(curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, host_tls));
    curl_vrfy_(curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, peer_tls));
    if (req.insecure_tls){
        out_resp.curlrc<<"insecure"<<eol;
    }
    if (req.cafile != "") {
        curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_CAINFO, Zeroterm(req.cafile)),"cacert",req.cafile,out_resp.curlrc);
    }
    if (req.certfile != "") {
        curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_SSLCERT, Zeroterm(req.certfile)),"cert",req.certfile,out_resp.curlrc);
    }
    if (req.keyfile != "") {
        curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_SSLKEY, Zeroterm(req.keyfile)),"key",req.keyfile,out_resp.curlrc);
    }

    // AWS SigV4 as curl's --aws-sigv4 does it.  A temporary STS credential adds its session
    // token as X-Amz-Security-Token in req.headers.
    if (req.aws_sigv4 != ""){
        curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_AWS_SIGV4,Zeroterm(req.aws_sigv4)),"aws-sigv4",req.aws_sigv4,out_resp.curlrc);
        curl_vrfy_(curl_easy_setopt(curl, CURLOPT_USERNAME,Zeroterm(req.username)));
        curl_vrfy_(curl_easy_setopt(curl, CURLOPT_PASSWORD,Zeroterm(req.password)));
    }

    // libcurl adds Accept-Encoding and inflates the reply, so the caller reads
    // plain text whatever coding the server chose
    if (req.accept_encoding != ""){
        curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING,Zeroterm(req.accept_encoding)),"compressed",req.accept_encoding,out_resp.curlrc);
    }

    // Timeouts
    // curl reads a long; a total_timeout_sec of 0 is no cap on the exchange
    curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, long(req.connect_timeout_sec)),"connect-timeout",req.connect_timeout_sec,out_resp.curlrc);
    curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_TIMEOUT, long(req.total_timeout_sec)),"max-time",req.total_timeout_sec,out_resp.curlrc);
    curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L),"keepalive-time", 1, out_resp.curlrc);
    // a transfer with no total cap still fails when the peer stalls: below
    // low_speed_limit bytes/s for low_speed_time seconds
    if (req.low_speed_limit > 0 && req.low_speed_time > 0) {
        curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, long(req.low_speed_limit)),"speed-limit",req.low_speed_limit,out_resp.curlrc);
        curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, long(req.low_speed_time)),"speed-time",req.low_speed_time,out_resp.curlrc);
    }

    // libcurl sends a request again when a kept-alive connection turns out closed, so a
    // write that must not run twice takes a new connection
    if (req.fresh_connect) {
        curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_FRESH_CONNECT, 1L),"fresh-connect",1,out_resp.curlrc);
    }

    // gRPC on a clear-text port speaks HTTP/2 with no upgrade; over TLS, ALPN picks h2
    if (req.http2) {
        curl_vrfy_rc(curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, long(CURL_HTTP_VERSION_2_PRIOR_KNOWLEDGE)),"http2-prior-knowledge",1,out_resp.curlrc);
    }

    // An outfile takes the reply body, so a download of any size holds no copy in memory.
    // A curlrc_only request sends nothing, so it opens no file and truncates none.
    if (req.outfile != "" && !req.curlrc_only) {
        out_resp.out_fd.fd = algo::OpenWrite(req.outfile, algo_FileFlags__throw);
        curl_vrfy_(curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &FileWriteCb));
    }
    if (req.outfile != "") {
        out_resp.curlrc<<"output = \""<<req.outfile<<"\""<<eol;
    }
    // An infile is the body, streamed: libcurl reads it as it sends, and the length
    // goes out ahead as Content-Length
    if (req.infile != "" && !req.curlrc_only) {
        out_resp.in_fd.fd = algo::OpenRead(req.infile, algo_FileFlags__throw);
        curl_vrfy_(curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L));
        curl_vrfy_(curl_easy_setopt(curl, CURLOPT_READFUNCTION, &FileReadCb));
        curl_vrfy_(curl_easy_setopt(curl, CURLOPT_READDATA, &out_resp));
        curl_vrfy_(curl_easy_setopt(curl, CURLOPT_INFILESIZE_LARGE, (curl_off_t)algo::GetFileSize(out_resp.in_fd.fd)));
    }
    if (req.infile != "") {
        out_resp.curlrc<<"upload-file = \""<<req.infile<<"\""<<eol;
    }

    // Method + body
    out_resp.curlrc<<"request = "<<req.method<<eol;
    if (req.method == "GET") {
        // default
    } else if (req.method == "HEAD") {
        // A HEAD answer states the length of a body it never sends.  As a custom verb it
        // would wait for that body until the timeout, so curl must see a HEAD too.
        out_resp.curlrc<<"head"<<eol;
        curl_vrfy_(curl_easy_setopt(curl, CURLOPT_NOBODY, 1L));
    } else if (req.method == "POST" && req.infile != "") {
        // CURLOPT_POST would turn the upload off and send an empty body: the upload
        // above streams the file, and the verb goes by name
        curl_vrfy_(curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "POST"));
    } else if (req.method == "POST") {
        curl_vrfy_(curl_easy_setopt(curl, CURLOPT_POST, 1L));
        if (req.body.ch_n) {
            out_resp.curlrc<<"data = "<<data_brkt<<(ch_N(req.body) > 4096 ? strptr("<large body>") : strptr(req.body))<<data_brkt<<eol;
            curl_vrfy_(curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req.body.ch_elems));
        }
        // A POST with no POSTFIELDS reads its body from stdin through the read callback, which
        // blocks on a terminal.  An explicit size, zero for empty, sends Content-Length: 0.
        curl_vrfy_(curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, req.body.ch_n));
    } else {
        curl_vrfy_(curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, Zeroterm(tempstr()<<req.method)));
        if (req.body.ch_n) {
            out_resp.curlrc<<"data = "<<data_brkt<<(ch_N(req.body) > 4096 ? strptr("<large body>") : strptr(req.body))<<data_brkt<<eol;
            curl_vrfy_(curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req.body.ch_elems));
            curl_vrfy_(curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, req.body.ch_n));
        }
    }
    return hdrs;
}

// -----------------------------------------------------------------------------
// Clear RESP of a previous exchange: a response describes the last exchange alone,
// and the write callbacks append to its body.  A caller that reuses one response
// for a sequence of calls, as a poll does, would otherwise parse the first answer
// again on every later call.
static void ClearResponse(lib_curl::FResponse &resp) {
    resp.code = 0;
    resp.body = "";
    resp.content_type = "";
    resp.status_line = "";
    resp.reason = "";
    resp.curlrc = "";
    lib_curl::headers_RemoveAll(resp);
}
// -----------------------------------------------------------------------------
// Internal: an attempt that returns the CURLcode of the transfer, so the caller
// decides whether a transport failure throws.  The header list and the files of
// the exchange are released whether the transfer succeeds or fails.  OUT_RESP
// starts empty (ClearResponse).
static CURLcode HttpJsonAttempt(lib_curl::FRequest &req, lib_curl::FResponse &out_resp){
    CURLcode out_cc(CURLE_OK);
    ClearResponse(out_resp);

    // One handle lives across requests, because a fresh one pays TCP+TLS setup (~70ms).
    // Reset keeps the connection cache, so requests to one host ride one connection.
    CURL *curl = (CURL*)(uintptr_t)lib_curl::_db.curl;
    if (curl) {
        curl_easy_reset(curl);
    } else {
        vrfy(curl = curl_easy_init(),"curl_easy_init failed");
        lib_curl::_db.curl = (u64)(uintptr_t)curl;
    }
    struct curl_slist *hdrs = CurlSetopt(curl, req, out_resp);
    struct curl_slist *connect = ConnectToSetopt(curl, req, out_resp);

    // Perform
    if (req.curlrc_only){
        out_cc = CURLE_OK;
    } else {
        out_cc = curl_easy_perform(curl);
        long response_code=0;// getinfo writes a long; a u16* would be overrun
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response_code);
        out_resp.code = (u16)response_code;
    }
    curl_slist_free_all(hdrs);
    curl_slist_free_all(connect);
    CloseFile(out_resp);
    return out_cc;
}
// ----------------- Public API -----------------
// Perform the request synchronously.  Throws on transport failure; returns true
// once a response arrived, whatever its HTTP status.  Read out_resp.code for
// the outcome.
bool lib_curl::Curl(lib_curl::FRequest &req, lib_curl::FResponse &out_resp){
    CURLcode out_cc(HttpJsonAttempt(req, out_resp));
    if (out_cc) {
        algo::Throw(tempstr()<<curl_easy_strerror(out_cc)<<": "<<Keyval("curlcode",int(out_cc)), algo::Errcode());
    }
    return out_cc == CURLE_OK;
}

// Return the value of header NAME of RESP, matched without case and trimmed, or empty when
// the answer has none.  The first such line of the last head answers: a status line starts a
// head, so an interim 100 Continue or a followed redirect never answers, and trailers count
// as the last head's.  The value points into RESP.
strptr lib_curl::GetHeader(lib_curl::FResponse &resp, strptr name) {
    strptr ret;
    bool found = false;
    ind_beg(lib_curl::FResponse_headers_curs, header, resp) {
        int colon = algo::FindChar(header, ':');
        if (algo::StartsWithQ(header, "HTTP/")) {
            ret = strptr();
            found = false;
        } else if (!found && colon > 0 && algo::StrEqual(algo::Trimmed(ch_FirstN(header, colon)), name, false)) {
            ret = algo::Trimmed(ch_RestFrom(header, colon + 1));
            found = true;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------
tempstr lib_curl::PrintCurlResp(lib_curl::FResponse &resp, bool nodate DFLTVAL(false)){
    tempstr out;
    out<<"# "<<Keyval("code",resp.code)<<eol;
    out<<"# "<<Keyval("reason",resp.reason)<<eol;
    out<<"# "<<Keyval("content",resp.content_type)<<eol;
    out<<"# "<<Keyval("body",resp.body)<<eol;
    out<<"# "<<Keyval("status_line",resp.status_line)<<eol;
    ind_beg(lib_curl::FResponse_headers_curs,header,resp) if (!(StartsWithQ(header,"Date:") && nodate)) {
        out<<"# "<<Keyval("header",header)<<eol;
    }ind_end;
    out<<"#---curlrc---"<<eol;
    out<<resp.curlrc<<eol;
    return out;
}

// -----------------------------------------------------------------------------
// Release EASY, the easy handle of CALL, with CALL's header and connect-to lists and
// files, once no multi handle holds it; CALL then names no handle.
static void CallRelease(lib_curl::FCall &call, CURL *easy) {
    curl_easy_cleanup(easy);
    curl_slist_free_all((struct curl_slist*)(uintptr_t)call.hdrs);
    curl_slist_free_all((struct curl_slist*)(uintptr_t)call.connect_to);
    CloseFile(call.resp);
    call.hdrs = 0;
    call.connect_to = 0;
    call.easy = 0;
    call.multi = 0;
}

// -----------------------------------------------------------------------------
// Take the easy handle of CALL, which a delete frees, off the multi handle that holds
// it, and release it with its lists and files: curl holds the call's response by
// address and would write into freed memory at the next byte of the exchange.  A call
// whose exchange ended holds no handle.
void lib_curl::easy_Cleanup(lib_curl::FCall &call) {
    if (call.easy) {
        CURL *easy = (CURL*)(uintptr_t)call.easy;
        curl_multi_remove_handle((CURLM*)(uintptr_t)call.multi, easy);
        CallRelease(call, easy);
        call.active = false;
    }
}

// -----------------------------------------------------------------------------
// Settle every finished exchange of the multi handle MULTI: record its status and
// transport error, release its handle, header list and files, clear active, and
// fire its done hook.  A hook may delete its own call and start the next exchange.
static void ReapCall(CURLM *multi) {
    bool drained = false;
    while (!drained) {
        int nleft = 0;
        CURLMsg *msg = curl_multi_info_read(multi, &nleft);
        if (!msg) {
            drained = true;
        } else if (msg->msg == CURLMSG_DONE) {
            CURL *easy = msg->easy_handle;
            CURLcode cc = msg->data.result;
            lib_curl::FCall *call = NULL;
            curl_easy_getinfo(easy, CURLINFO_PRIVATE, (char**)&call);
            long response_code = 0;// getinfo writes a long; a u16* would be overrun
            curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &response_code);
            call->resp.code = (u16)response_code;
            // a refusal the write callback named stands over curl's generic write error
            if (cc != CURLE_OK && ch_N(call->err) == 0) {
                call->err = curl_easy_strerror(cc);
            }
            curl_multi_remove_handle(multi, easy);
            CallRelease(*call, easy);
            call->active = false;
            done_Call(*call, *call);
        }
    }
}

// -----------------------------------------------------------------------------
// Clear the previous answer of CALL, since a call is reused to retry, stamp its
// begin_time, and return a new easy handle set up from call.req, which names CALL as
// its private pointer.  A setup that throws cleans up the handle and closes the files
// it opened.
static CURL *NewEasy(lib_curl::FCall &call) {
    ClearResponse(call.resp);
    call.err = "";
    call.begin_time = algo::CurrUnTime();
    CURL *easy = curl_easy_init();
    vrfy(easy, "curl_easy_init failed");
    try {
        call.hdrs = (u64)(uintptr_t)CurlSetopt(easy, call.req, call.resp);
        call.connect_to = (u64)(uintptr_t)ConnectToSetopt(easy, call.req, call.resp);
    } catch (algo_lib::ErrorX &) {
        curl_easy_cleanup(easy);
        CloseFile(call.resp);
        throw;
    }
    curl_easy_setopt(easy, CURLOPT_PRIVATE, (void*)&call);
    // a request that asks for multiplex waits for the host's first connection to
    // share it over HTTP/2; toward an http:// host it waits for that first answer
    if (call.req.multiplex) {
        curl_easy_setopt(easy, CURLOPT_PIPEWAIT, 1L);
    }
    return easy;
}

// -----------------------------------------------------------------------------
// Add EASY, the easy handle of CALL, to the multi handle MULTI, which starts its
// exchange.  A refused add releases the handle, header list and files and throws,
// so a caller that catches it holds no curl state of CALL and may delete it.
static void AddEasy(CURLM *multi, CURL *easy, lib_curl::FCall &call) {
    CURLMcode mc = curl_multi_add_handle(multi, easy);
    if (mc != CURLM_OK) {
        CallRelease(call, easy);
    } else {
        call.easy = (u64)(uintptr_t)easy;
        call.multi = (u64)(uintptr_t)multi;
    }
    vrfy(mc == CURLM_OK, tempstr()<<"lib_curl.multi_add_failed"<<Keyval("comment",curl_multi_strerror(mc)));
}

// -----------------------------------------------------------------------------
// Advance every transfer waiting on FD, then settle what finished.  FD is
// CURL_SOCKET_TIMEOUT when the caller is curl's timer.
static void SockAction(curl_socket_t fd, int ev_bitmask) {
    int nrunning = 0;
    CURLMcode mc = curl_multi_socket_action((CURLM*)(uintptr_t)lib_curl::_db.curlm, fd, ev_bitmask, &nrunning);
    vrfy(mc == CURLM_OK, tempstr()<<"lib_curl.multi_failed"<<Keyval("comment",curl_multi_strerror(mc)));
    ReapCall((CURLM*)(uintptr_t)lib_curl::_db.curlm);
}

// -----------------------------------------------------------------------------
// An epoll event on one of curl's sockets: name the ready directions and let
// curl move its transfer along.  The re-arm is required: this epoll is
// edge-triggered, and curl writes a large body one chunk per call, so a
// transfer stops without a fresh edge.
static void OnSockEvt(lib_curl::FSock &sock, algo_lib::FIohook &iohook) {
    int ev_bitmask = 0;
    if (read_Get(iohook.flags)) {
        ev_bitmask |= CURL_CSELECT_IN;
    }
    if (write_Get(iohook.flags)) {
        ev_bitmask |= CURL_CSELECT_OUT;
    }
    if (err_Get(iohook.flags)) {
        ev_bitmask |= CURL_CSELECT_ERR;
    }
    algo::Fildes fildes = sock.iohook.fildes;
    SockAction(fildes.value, ev_bitmask);
    if (sock.iohook.in_epoll && sock.iohook.fildes == fildes) {
        algo_lib::IohookAdd(sock.iohook, sock.iohook.evt_flags);
    }
}

// -----------------------------------------------------------------------------
// curl's request to watch FD, change its watched directions, or stop.  A row is
// never freed here because a later event in the scheduler's current batch can
// still name it; released rows go on a free list.
static int SockCb(CURL *easy, curl_socket_t fd, int what, void *userp, void *socketp) {
    (void)easy;
    CURLM *multi = (CURLM*)userp;
    lib_curl::FSock *sock = (lib_curl::FSock*)socketp;
    if (what == CURL_POLL_REMOVE) {
        if (sock) {
            algo_lib::IohookRemove(sock->iohook);
            sock->iohook.fildes = algo::Fildes();
            lib_curl::zd_sock_free_Insert(*sock);
            curl_multi_assign(multi, fd, NULL);
        }
    } else {
        if (!sock) {
            sock = lib_curl::zd_sock_free_RemoveFirst();
            if (!sock) {
                sock = &lib_curl::sock_Alloc();
            }
            // curl opens and closes this descriptor; the hook only watches it.
            sock->iohook.nodelete = true;
            callback_Set2(sock->iohook, *sock, OnSockEvt);
            curl_multi_assign(multi, fd, sock);
            // the threaded resolver's socketpair comes blocking, and an edge-triggered hook refuses it
            (void)algo::SetBlockingMode(algo::Fildes(fd), false);
        }
        sock->iohook.fildes = algo::Fildes(fd);
        algo::IOEvtFlags flags;
        read_Set(flags, what == CURL_POLL_IN || what == CURL_POLL_INOUT);
        write_Set(flags, what == CURL_POLL_OUT || what == CURL_POLL_INOUT);
        algo_lib::IohookAdd(sock->iohook, flags);
    }
    return 0;
}

// -----------------------------------------------------------------------------
// curl's request to be called back in TIMEOUT_MS, or -1 for no timer.  The
// timehook stands down so an idle process can sleep.
static int TimerCb(CURLM *multi, long timeout_ms, void *userp) {
    (void)multi;
    (void)userp;
    if (timeout_ms < 0) {
        algo_lib::bh_timehook_Remove(lib_curl::_db.th_curl);
    } else {
        algo_lib::ThScheduleIn(lib_curl::_db.th_curl, algo::ToSchedTime(double(timeout_ms) / 1000.0));
    }
    return 0;
}

// -----------------------------------------------------------------------------
// curl's timer expired: let it time out whatever it was waiting on.
static void CurlTimerStep() {
    SockAction(CURL_SOCKET_TIMEOUT, 0);
}

// -----------------------------------------------------------------------------
// The multi handle of every asynchronous exchange, created on first use.  One
// handle per process is one connection cache.
static CURLM *Curlm() {
    CURLM *ret = (CURLM*)(uintptr_t)lib_curl::_db.curlm;
    if (!ret) {
        vrfy(ret = curl_multi_init(),"curl_multi_init failed");
        lib_curl::_db.curlm = (u64)(uintptr_t)ret;
        curl_multi_setopt(ret, CURLMOPT_SOCKETFUNCTION, &SockCb);
        curl_multi_setopt(ret, CURLMOPT_SOCKETDATA, ret);
        curl_multi_setopt(ret, CURLMOPT_TIMERFUNCTION, &TimerCb);
        hook_Set0(lib_curl::_db.th_curl, CurlTimerStep);
    }
    return ret;
}

// -----------------------------------------------------------------------------
// Start CALL's exchange and return at once.  The done hook fires when the
// response is complete or the transport gave up, reads resp and err, and
// disposes of the row.  CALL must stay in place until then, because curl holds
// the body by address.
void lib_curl::CurlBegin(lib_curl::FCall &call) {
    CURLM *multi = Curlm();
    CURL *easy = NewEasy(call);
    // an outfile keeps the file write callback of CurlSetopt
    if (call.req.outfile == "") {
        curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, &CallWriteCb);
        curl_easy_setopt(easy, CURLOPT_WRITEDATA, (void*)&call);
    }
    AddEasy(multi, easy, call);
}

// -----------------------------------------------------------------------------
// Take every call off zd_call_data.  A call's response gains bytes as they
// arrive, and the done hook reads the whole body, so a program that waits for
// the hook has nothing to do here.  A program that sends the body on as it
// arrives replaces this step with its own, through an alias of the list.
void lib_curl::zd_call_data_Step() {
    while (lib_curl::zd_call_data_RemoveFirst()) {
    }
}

// -----------------------------------------------------------------------------
// The multi handle of CurlStart, created on first use.  CurlWait drives it, so no
// event loop is needed; one handle is one connection cache, and a request to a host
// that answered before rides the connection it left open.
static CURLM *CurlmPoll() {
    CURLM *ret = (CURLM*)(uintptr_t)lib_curl::_db.curlm_poll;
    if (!ret) {
        vrfy(ret = curl_multi_init(),"curl_multi_init failed");
        lib_curl::_db.curlm_poll = (u64)(uintptr_t)ret;
    }
    return ret;
}

// -----------------------------------------------------------------------------
// Start CALL's exchange and return at once, for a program without an event loop.
// The exchange moves only inside CurlWait, which runs every started exchange, so
// several started ones run at the same time.  CALL must stay in place until it
// ends, because curl holds it by address.
void lib_curl::CurlStart(lib_curl::FCall &call) {
    CURLM *multi = CurlmPoll();
    AddEasy(multi, NewEasy(call), call);
    call.active = true;
}

// -----------------------------------------------------------------------------
// Move every exchange that CurlStart started, settle the ones that end, then wait up
// to TIMEOUT_MS for a socket to be ready.  A caller that waits for a time of its own
// calls this, so the exchanges in flight keep moving meanwhile.
void lib_curl::CurlRun(int timeout_ms) {
    CURLM *multi = CurlmPoll();
    int nrunning = 0;
    CURLMcode mc = curl_multi_perform(multi, &nrunning);
    vrfy(mc == CURLM_OK, tempstr()<<"lib_curl.multi_failed"<<Keyval("comment",curl_multi_strerror(mc)));
    ReapCall(multi);
    mc = curl_multi_poll(multi, NULL, 0, timeout_ms, NULL);
    vrfy(mc == CURLM_OK, tempstr()<<"lib_curl.multi_failed"<<Keyval("comment",curl_multi_strerror(mc)));
}

// -----------------------------------------------------------------------------
// Run every exchange that CurlStart started until CALL's ends.  Read call.resp, and
// call.err for a transport failure.  A call that is not active returns at once.
void lib_curl::CurlWait(lib_curl::FCall &call) {
    CURLM *multi = CurlmPoll();
    while (call.active) {
        int nrunning = 0;
        CURLMcode mc = curl_multi_perform(multi, &nrunning);
        vrfy(mc == CURLM_OK, tempstr()<<"lib_curl.multi_failed"<<Keyval("comment",curl_multi_strerror(mc)));
        ReapCall(multi);
        if (call.active) {
            mc = curl_multi_poll(multi, NULL, 0, 1000, NULL);
            vrfy(mc == CURLM_OK, tempstr()<<"lib_curl.multi_failed"<<Keyval("comment",curl_multi_strerror(mc)));
        }
    }
}

// -----------------------------------------------------------------------------
// Return the host that the url URL names, read as curl reads it: the authority
// follows the scheme and ends at the first '/', '?' or '#'; a user part ends at
// the last '@' of the authority; the host ends at the port, and an IPv6 address
// loses its brackets.  So http://a?@127.0.0.1 names host a.
static tempstr GetUrlHost(strptr url) {
    strptr rest(url);
    algo::i32_Range scheme(algo::substr_FindFirst(rest, strptr("://")));
    if (scheme.end > scheme.beg) {
        rest = algo::RestFrom(rest, scheme.end);
    }
    int end = 0;
    while (end < elems_N(rest) && rest[end] != '/' && rest[end] != '?' && rest[end] != '#') {
        end++;
    }
    rest = algo::ch_FirstN(rest, end);
    algo::i32_Range at(algo::ch_FindLast(rest, '@'));
    if (at.end > at.beg) {
        rest = algo::RestFrom(rest, at.end);
    }
    tempstr ret;
    if (algo::StartsWithQ(rest, "[")) {
        algo::i32_Range close(algo::ch_FindFirst(rest, ']'));
        ret << algo::ch_GetRegion(rest, 1, close.beg - 1);
    } else {
        algo::i32_Range colon(algo::ch_FindFirst(rest, ':'));
        ret << algo::ch_FirstN(rest, colon.beg);
    }
    return ret;
}

// -----------------------------------------------------------------------------
// Stop the run when ENDPOINT, the value of the flag FLAG, names a host other than
// a loopback address: 127.0.0.1, ::1 or localhost.  An -endpoint sends a tool's
// calls, its credentials among them, to a local fake, so a run that names another
// host stops before its first call.  An endpoint that passes also unsets every
// proxy variable curl reads (http_proxy, https_proxy, HTTP_PROXY, HTTPS_PROXY,
// ALL_PROXY, all_proxy) in the process environment: curl would send a loopback
// call to the proxy, and a child process inherits the environment, so the rule
// holds through every process of the run.  An empty ENDPOINT passes and
// keeps the proxies.
void lib_curl::CheckEndpoint(strptr flag, strptr endpoint) {
    tempstr host(GetUrlHost(endpoint));
    bool loopback = host == "127.0.0.1" || host == "::1" || algo::StrEqual(host, "localhost", false);
    vrfy(endpoint == "" || loopback, tempstr("lib_curl.endpoint")
         << Keyval("flag", flag)
         << Keyval("endpoint", endpoint)
         << Keyval("host", host)
         << Keyval("comment", "the flag reaches a local fake only: its host is 127.0.0.1, ::1 or localhost"));
    if (endpoint != "") {
        unsetenv(algo_lib::dev_envvar_http_proxy);
        unsetenv(algo_lib::dev_envvar_https_proxy);
        unsetenv(algo_lib::dev_envvar_HTTP_PROXY);
        unsetenv(algo_lib::dev_envvar_HTTPS_PROXY);
        unsetenv(algo_lib::dev_envvar_ALL_PROXY);
        unsetenv(algo_lib::dev_envvar_all_proxy);
    }
}

// -----------------------------------------------------------------------------
// Return the url that a call to URL goes to with ENDPOINT, a local fake: URL itself
// when ENDPOINT is empty or URL is no https url, and else ENDPOINT, a slash, and URL
// without its https://, so one fake serves every host and tells them apart by the
// first path component.
tempstr lib_curl::GetEndpointUrl(strptr endpoint, strptr url) {
    tempstr ret;
    if (endpoint != "" && algo::StartsWithQ(url, "https://")) {
        ret << endpoint;
        if (!algo::EndsWithQ(endpoint, "/")) {
            ret << "/";
        }
        ret << algo::RestFrom(url, 8);
    } else {
        ret << url;
    }
    return ret;
}
