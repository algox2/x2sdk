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
// Target: otlptraf (exe) -- OTLP load sender: send synthetic or replayed OTLP batches over HTTP or Kafka at a set rate
// Exceptions: yes
// Source: cpp/otlptraf/grpc.cpp
//
// The grpc framing, x2db.otlpframing:grpc: each export is one gRPC call of its signal's
// Export rpc (the grpcpath of pbapidb.rpcwire), an HTTP/2 POST whose body is one
// otlptraf.GrpcFrame holding the protobuf request.  grpc:// speaks HTTP/2 in clear text
// from the first byte, grpcs:// over TLS; the calls of one host share its connection.
// An export passes when the server answers 200, grpc-status 0 in the trailers, and a
// response whose partial_success rejects no item.  A -replay batch, OTLP JSON, goes as
// protobuf; -gzip compresses the message under grpc-encoding gzip.  An export that does
// not become one message (a batch that does not convert, a message past the length the
// prefix holds) fails without a call, and the run goes on.

#include "include/algo.h"
#include "include/otlptraf.h"
#include "include/lib_gzip.h"
#include "include/lib_otlp.h"

// Return the value of the header or trailer NAME of RESP, matched without case, or empty.
static tempstr GrpcHeader(lib_curl::FResponse &resp, strptr name) {
    tempstr ret;
    ind_beg(lib_curl::FResponse_headers_curs, line, resp) {
        if (algo::StrEqual(algo::Trimmed(algo::Pathcomp(line, ":LL")), name, false)) {
            ret = algo::Trimmed(algo::Pathcomp(line, ":LR"));
        }
    }ind_end;
    return ret;
}

// Most bytes of an answer's message once inflated: a response holds a count and a message.
static const i64 AnswerMax = 1 << 20;

// Done hook of a grpc export: read the status and the answer, which the server may
// compress with the request's grpc-encoding, and finish the export.
static void OnGrpcDone(otlptraf::FExport &exp, lib_curl::FCall &call) {
    tempstr status(GrpcHeader(call.resp, "grpc-status"));
    bool answered = call.err == "" && call.resp.code == 200 && status == "0";
    i64 rejected = 0;
    tempstr err(call.err);
    otlptraf::GrpcFrame_curs frame;
    otlptraf::GrpcFrame_curs_Reset(frame, algo::memptr((u8*)call.resp.body.ch_elems, call.resp.body.ch_n));
    if (answered && otlptraf::GrpcFrame_curs_ValidQ(frame)) {
        otlptraf::GrpcFrame &msg = *otlptraf::GrpcFrame_curs_Access(frame);
        algo::memptr pb = otlptraf::payload_Getary(msg);
        cstring inflated;
        if (msg.compressed != 0) {
            try {
                lib_gzip::Gunzip(algo::memptr_ToStrptr(pb), inflated, AnswerMax);
                pb = strptr_ToMemptr(inflated);
            } catch (algo_lib::ErrorX &x) {
                answered = false;
                err = tempstr() << "the compressed answer does not inflate: " << x.str;
            }
        }
        if (answered) {
            rejected = otlptraf::RejectedPbuf(pb);
        }
    }
    tempstr fail;
    if (!answered || rejected > 0) {
        fail << Keyval("url", call.req.url) << Keyval("code", call.resp.code) << Keyval("grpc_status", status)
             << Keyval("grpc_message", GrpcHeader(call.resp, "grpc-message")) << Keyval("err", err)
             << Keyval("rejected", rejected);
    }
    bool reached = call.err == "";
    lib_curl::call_Delete(call);
    otlptraf::FinishExport(exp, reached, rejected, fail);
}

// Open the grpc framing: libcurl opens the connection with the first call, so the
// sending starts at once.
void otlptraf::otlpframing_grpc_open(otlptraf::FDb &db) {
    (void)db;
    StartSending();
}

// Print the export EXP as the http framing prints it: one line of OTLP JSON.
void otlptraf::otlpframing_grpc_print(otlptraf::FExport &exp) {
    otlptraf::otlpframing_http_print(exp);
}

// Call the Export rpc of the signal of EXP with its protobuf request in one GrpcFrame,
// gzipped under -gzip, with what PrepCall gives each call.  An export that does not
// become one GrpcFrame fails at once, with no call.
void otlptraf::otlpframing_grpc_start(otlptraf::FExport &exp) {
    otlptraf::FDb &db = otlptraf::_db;
    cstring body;
    bool json = false;
    otlptraf::NextBody(body, json, exp);
    algo::ByteAry &pb = db.framebuf;
    ary_RemoveAll(pb);
    tempstr err;
    if (!json) {
        ary_Addary(pb, strptr_ToMemptr(body));
    } else if (!lib_otlp::JsonToPbuf(body, *exp.p_otlpsignal->p_lib, pb)) {
        err = "a -replay batch does not convert to protobuf";
    }
    tempstr zipped;
    if (err == "" && db.cmdline.gzip) {
        lib_gzip::Gzip(algo::memptr_ToStrptr(ary_Getary(pb)), zipped);
    }
    algo::ByteAry frame;
    if (err == "" && !otlptraf::GrpcFrame_FmtByteAry(frame, db.cmdline.gzip ? 1 : 0, db.cmdline.gzip ? strptr_ToMemptr(zipped) : ary_Getary(pb))) {
        err = "the export exceeds the gRPC message length";
    }
    if (err != "") {
        otlptraf::FinishExport(exp, false, 0, tempstr() << Keyval("url", db.cmdline.url) << Keyval("err", err));
    } else {
        lib_curl::FCall &call = lib_curl::call_Alloc();
        if (db.cmdline.gzip) {
            lib_curl::headers_Alloc(call.req) = "grpc-encoding: gzip";
        }
        call.req.body = algo::memptr_ToStrptr(ary_Getary(frame));
        call.req.method = "POST";
        call.req.url = tempstr() << (algo::Pathcomp(db.cmdline.url, ":LL") == "grpcs" ? "https:" : "http:")
                                 << algo::Pathcomp(db.cmdline.url, ":LR") << exp.p_otlpsignal->p_lib->p_rpc->grpcpath;
        call.req.http2 = true;
        call.req.multiplex = true;
        lib_curl::headers_Alloc(call.req) = "Content-Type: application/grpc";
        lib_curl::headers_Alloc(call.req) = "TE: trailers";
        otlptraf::PrepCall(call.req);
        lib_curl::done_Set2(call, exp, OnGrpcDone);
        exp.n_byte = u32(ch_N(call.req.body));
        otlptraf::BeginSend(exp);
        lib_curl::CurlBegin(call);
    }
}
