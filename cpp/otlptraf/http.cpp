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
// Target: otlptraf (exe) -- OTLP load sender: send synthetic or replayed OTLP batches, or Prometheus remote_write requests, over HTTP or Kafka at a set rate
// Exceptions: yes
// Source: cpp/otlptraf/http.cpp
//
// The http framing, x2db.otlpframing:http: each export is one POST of its body to
// <url><httppath of its signal's rpc> on the keep-alive connections of one libcurl multi handle,
// with the headers of OTEL_EXPORTER_OTLP_HEADERS.  An export passes when the server
// answers a 2xx and its partialSuccess rejects no item.  SetAnswer, which every libcurl
// framing's done hook calls, records each answer's status and body bytes for the report.

#include "include/algo.h"
#include "include/otlptraf.h"
#include "include/lib_gzip.h"
#include "include/gen/otlppb_gen.h"
#include "include/gen/otlppb_gen.inl.h"
#include "include/lib_json.h"
#include "include/lib_otlp.h"

// Return the items that PB, the protobuf of an Export*ServiceResponse, rejects:
// partial_success's first field.  The three response messages share that layout, so
// the trace response reads each.  An empty answer, or a negative count, rejects none.
i64 otlptraf::RejectedPbuf(algo::memptr pb) {
    i64 ret = 0;
    otlppb::ExportTraceServiceResponse answer;
    if (otlppb::ExportTraceServiceResponse_PbufDecode(pb, answer)) {
        ret = answer.partial_success.rejected_spans;
    }
    return i64_Max(ret, 0);
}

// Return the items the server's answer RESP to an export of SIGNAL rejects: the
// partialSuccess count x2db.otlpsignal names in a JSON answer (none when negative), or
// RejectedPbuf of a protobuf one.
static i64 Rejected(lib_curl::FResponse &resp, lib_otlp::FOtlpsignal &signal) {
    i64 ret = 0;
    if (algo::FindStr(resp.content_type, "json") >= 0) {
        lib_json::FParser parser;
        lib_json::JsonParse(parser, resp.body);
        lib_json::JsonParse(parser, "");
        if (parser.root_node) {
            ret = algo::ParseI64(lib_json::strptr_Get(parser.root_node, tempstr() << "partialSuccess." << signal.rejected), 0);
        }
    } else {
        ret = otlptraf::RejectedPbuf(algo::memptr((u8*)resp.body.ch_elems, resp.body.ch_n));
    }
    return i64_Max(ret, 0);
}

// Return the text of a failed http(s) call CALL, which otlptraf.fail prints: its url, status
// and transport error, the Retry-After of an answer that has one, the items REJECTED, and the
// answer's first 500 bytes.
tempstr otlptraf::HttpFail(lib_curl::FCall &call, i64 rejected) {
    tempstr ret;
    strptr retry_after = lib_curl::GetHeader(call.resp, "Retry-After");
    ret << Keyval("url", call.req.url) << Keyval("code", call.resp.code) << Keyval("err", call.err);
    if (ch_N(retry_after) > 0) {
        ret << Keyval("retry_after", retry_after);
    }
    ret << Keyval("rejected", rejected) << Keyval("answer", FirstN(ch_Getary(call.resp.body), 500));
    return ret;
}

// Set the answer fields of EXP from CALL, which a libcurl framing's done hook ends: code,
// the HTTP status, and n_answer_byte, the bytes of the answer body.  A call that ends in a
// transport error leaves both 0.  FinishExport counts them in report.otlptraf.
void otlptraf::SetAnswer(otlptraf::FExport &exp, lib_curl::FCall &call) {
    if (call.err == "") {
        exp.code = u32(call.resp.code);
        exp.n_answer_byte = u32(ch_N(call.resp.body));
    }
}

// Done hook of an http or promwrite export EXP, which CALL ends: the export passes on a 2xx
// answer whose partialSuccess rejects no item (a 204's empty body rejects none); any other
// answer or a transport error fails it with HttpFail's text.  Deletes CALL and finishes EXP.
void otlptraf::OnHttpDone(otlptraf::FExport &exp, lib_curl::FCall &call) {
    otlptraf::SetAnswer(exp, call);
    bool answered = call.err == "" && call.resp.code >= 200 && call.resp.code < 300;
    i64 rejected = answered ? Rejected(call.resp, *exp.p_otlpsignal->p_lib) : 0;
    bool reached = call.err == "";
    tempstr fail;
    if (!answered || rejected > 0) {
        fail << otlptraf::HttpFail(call, rejected);
    }
    lib_curl::call_Delete(call);
    otlptraf::FinishExport(exp, reached, rejected, fail);
}

// Open the http framing: libcurl opens each connection with its first request, so the
// sending starts at once.
void otlptraf::otlpframing_http_open(otlptraf::FDb &db) {
    (void)db;
    StartSending();
}

// Print the export EXP as one line of OTLP JSON: a -replay batch as its JSON, and a
// protobuf export as lib_otlp decodes it, so the print checks the encoder against the decoder.
void otlptraf::otlpframing_http_print(otlptraf::FExport &exp) {
    cstring body;
    bool json = false;
    NextBody(body, json, exp);
    cstring out;
    if (json) {
        out = body;
    } else {
        vrfy(lib_otlp::PbufToJson(algo::memptr((u8*)body.ch_elems, body.ch_n), *exp.p_otlpsignal->p_lib, out),
             "otlptraf: lib_otlp does not decode the export otlptraf encoded");
    }
    prlog(out);
}

// Post the export EXP: its body, gzipped under -gzip, to its signal's path, with the
// headers of OTEL_EXPORTER_OTLP_HEADERS.
void otlptraf::otlpframing_http_start(otlptraf::FExport &exp) {
    otlptraf::FDb &db = otlptraf::_db;
    lib_curl::FCall &call = lib_curl::call_Alloc();
    bool json = false;
    NextBody(call.req.body, json, exp);
    call.req.method = "POST";
    call.req.url = tempstr() << db.cmdline.url << exp.p_otlpsignal->p_lib->p_rpc->httppath;
    lib_curl::headers_Alloc(call.req) = json ? "Content-Type: application/json" : "Content-Type: application/x-protobuf";
    if (db.cmdline.gzip) {
        tempstr zipped;
        lib_gzip::Gzip(call.req.body, zipped);
        call.req.body = zipped;
        lib_curl::headers_Alloc(call.req) = "Content-Encoding: gzip";
    }
    otlptraf::PrepCall(call.req);
    lib_curl::done_Set2(call, exp, otlptraf::OnHttpDone);
    exp.n_byte = u32(ch_N(call.req.body));
    otlptraf::BeginSend(exp);
    lib_curl::CurlBegin(call);
}
