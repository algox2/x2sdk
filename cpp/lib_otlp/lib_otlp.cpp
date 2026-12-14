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
// Target: lib_otlp (lib) -- OTLP records of x2gw's route decoded into typed export requests: headers, JSON or protobuf, gzip
// Exceptions: yes
// Source: cpp/lib_otlp/lib_otlp.cpp
//
// lib_otlp reads the records of OTLP streams (txt/x2/otlp.md).  x2gw's OTLP route appends an
// x2.HeadersMsg whose canonical header block holds the request's kept headers, around an
// x2.PbufMsg of one split export request; a record an older gateway wrote holds the body as
// received, JSON or protobuf, plain or gzip.  A Collector's kafka exporter writes a Kafka
// topic, whose record holds the export request as its value, protobuf or JSON.  For the route
// it reads a JSON export into protobuf through lib_pb (JsonToPbuf, jsonpb.cpp) and splits an
// export to a byte limit (split.cpp).  GetRequest decodes a record of either stream and any encoding into the
// typed otlppb export request of its signal (lib_otlp.Otlpreq), JSON through its protobuf, by
// the code amc generates (PbufDecode), so a reader of an OTLP stream takes one path for every
// record, and the field numbers and JSON names live only in proto/otlppb/otlp.proto and its rows.

#include "include/algo.h"
#include "include/lib_otlp.h"
#include "include/lib_x2prot.h"
#include "include/lib_gzip.h"
#include "include/lib_pb.h"
#include "include/lib_http.h"
#include "include/gen/otlppb_gen.h"
#include "include/gen/otlppb_gen.inl.h"

// Return the HTTP header lines ("Key: value", one per line) that OTEL_EXPORTER_OTLP_HEADERS
// asks an exporter to send: k=v pairs split on ',', the value percent-decoded, as the
// OpenTelemetry SDKs read it.  A pair with no '=', a key that is no HTTP token, or a decoded
// value that holds a control byte (a %0A would start a header of its own) stops the run.
tempstr lib_otlp::ExportHeaders() {
    tempstr ret;
    const char *env = getenv(algo_lib::dev_envvar_OTEL_EXPORTER_OTLP_HEADERS);
    ind_beg(algo::Sep_curs, pair, strptr(env ? env : ""), ',') {
        if (elems_N(algo::Trimmed(pair)) > 0) {
            strptr key = algo::Trimmed(algo::Pathcomp(pair, "=LL"));
            vrfy(algo::FindChar(pair, '=') >= 0 && elems_N(key) > 0, tempstr() << "lib_otlp.bad_header"
                 << Keyval("comment", tempstr() << algo_lib::dev_envvar_OTEL_EXPORTER_OTLP_HEADERS
                           << " holds a pair that is no key=value"));
            tempstr value(algo::UrlDecode(algo::Trimmed(algo::Pathcomp(pair, "=LR")), false));
            vrfy(lib_http::HeaderNameQ(key) && lib_http::HeaderValueQ(value), tempstr() << "lib_otlp.bad_header"
                 << Keyval("key", key)
                 << Keyval("comment", tempstr() << algo_lib::dev_envvar_OTEL_EXPORTER_OTLP_HEADERS
                           << " holds a key that is no HTTP token or a value with a control byte"));
            ret << key << ": " << value << eol;
        }
    }ind_end;
    return ret;
}

// Return the signal whose export rpc has OTLP/HTTP path PATH, NULL for none.
lib_otlp::FOtlpsignal *lib_otlp::SignalByHttppath(strptr path) {
    lib_otlp::FRpcwire *rpcwire = lib_otlp::ind_rpcwire_httppath_Find(path);
    return rpcwire ? rpcwire->c_otlpsignal : NULL;
}

// Return the header NAME of the canonical header block HDR (any case), or empty.
tempstr lib_otlp::GetHeader(strptr hdr, strptr name) {
    strptr walk(hdr);
    strptr hname, hvalue;
    tempstr ret;
    bool found = false;
    while (!found && lib_x2prot::HdrPairNext(walk, hname, hvalue)) {
        found = algo::StrEqual(hname, name, false);
        ret = found ? tempstr(hvalue) : ret;
    }
    return ret;
}

// Return the most bytes a batch takes as text: 16 MiB, inflated, as JSON text, or as the JSON
// its protobuf becomes.  A gateway record holds at most a few MB of gzip, so an exporter's
// batch stays far below it.  The JSON read (JsonToPbuf) keeps no tree, so its memory is the
// protobuf it writes, which is shorter than the text.
i64 lib_otlp::BatchMax() {
    return i64(16) << 20;
}

// Replace OUT with the OTLP JSON of PB, the export request of SIGNAL, a row of x2db.otlpsignal
// (PbufToReq, ReqToJson).  Return false for a batch that does not decode within algo_lib's wire
// depth and allocation bounds, one that holds no resource, or one whose JSON passes BatchMax;
// OUT is then empty.
bool lib_otlp::PbufToJson(algo::memptr pb, lib_otlp::FOtlpsignal &signal, cstring &out) {
    lib_otlp::Otlpreq req;
    req.ok = lib_otlp::PbufToReq(pb, signal, req);
    return lib_otlp::ReqToJson(req, out);
}

// Print CONV.req->traces as OTLP JSON into CONV.out, up to BatchMax; CONV.ok says it held.
void lib_otlp::otlpsignal_traces_tojson(lib_otlp::Pbconv &conv) {
    conv.ok = otlppb::ExportTraceServiceRequest_PbufJson(conv.req->traces, *conv.out, lib_otlp::BatchMax());
}

// Print CONV.req->logs as OTLP JSON into CONV.out, up to BatchMax; CONV.ok says it held.
void lib_otlp::otlpsignal_logs_tojson(lib_otlp::Pbconv &conv) {
    conv.ok = otlppb::ExportLogsServiceRequest_PbufJson(conv.req->logs, *conv.out, lib_otlp::BatchMax());
}

// Print CONV.req->metrics as OTLP JSON into CONV.out, up to BatchMax; CONV.ok says it held.
void lib_otlp::otlpsignal_metrics_tojson(lib_otlp::Pbconv &conv) {
    conv.ok = otlppb::ExportMetricsServiceRequest_PbufJson(conv.req->metrics, *conv.out, lib_otlp::BatchMax());
}

// Decode the protobuf CONV.pb into CONV.req->traces.  CONV.ok says it decoded and holds a resource.
void lib_otlp::otlpsignal_traces_toreq(lib_otlp::Pbconv &conv) {
    otlppb::ExportTraceServiceRequest &req = conv.req->traces;
    conv.ok = otlppb::ExportTraceServiceRequest_PbufDecode(conv.pb, req) && req.resource_spans_n > 0;
}

// Decode the protobuf CONV.pb into CONV.req->logs.  CONV.ok says it decoded and holds a resource.
void lib_otlp::otlpsignal_logs_toreq(lib_otlp::Pbconv &conv) {
    otlppb::ExportLogsServiceRequest &req = conv.req->logs;
    conv.ok = otlppb::ExportLogsServiceRequest_PbufDecode(conv.pb, req) && req.resource_logs_n > 0;
}

// Decode the protobuf CONV.pb into CONV.req->metrics.  CONV.ok says it decoded and holds a resource.
void lib_otlp::otlpsignal_metrics_toreq(lib_otlp::Pbconv &conv) {
    otlppb::ExportMetricsServiceRequest &req = conv.req->metrics;
    conv.ok = otlppb::ExportMetricsServiceRequest_PbufDecode(conv.pb, req) && req.resource_metrics_n > 0;
}

// Decode the protobuf export request PB of SIGNAL, a row of x2db.otlpsignal, into REQ through
// the row's toreq hook, and set REQ.signal.  Return false for a request that does not decode
// within algo_lib's wire depth and allocation bounds, or one that holds no resource, which no
// exporter sends (an empty body decodes as an empty request).
bool lib_otlp::PbufToReq(algo::memptr pb, lib_otlp::FOtlpsignal &signal, lib_otlp::Otlpreq &req) {
    lib_otlp::Pbconv conv;
    conv.pb = pb;
    conv.req = &req;
    req.signal = &signal;
    lib_otlp::toreq_Call(signal, conv);
    return conv.ok;
}

// Decode the OTLP JSON text TEXT as the export request of SIGNAL into REQ: its protobuf
// (JsonToPbuf), decoded as a protobuf record is (PbufToReq), and set REQ.signal.  Return false
// for text past BatchMax, text that is no JSON object, a value its field refuses (a field of
// the wrong type, an id that is no hex), or a request that holds no resource of SIGNAL.
bool lib_otlp::JsonToReq(strptr text, lib_otlp::FOtlpsignal &signal, lib_otlp::Otlpreq &req) {
    req.signal = &signal;
    bool ok = lib_otlp::JsonToPbuf(text, signal, _db.jsonreqpb);
    ok = ok && lib_otlp::PbufToReq(ary_Getary(_db.jsonreqpb), signal, req);
    return ok;
}

// Decode the OTLP batch of the record MSG, an x2.HeadersMsg around the body (dispatch
// lib_otlp.Payload), into REQ, the typed export request of the signal whose path the header
// :path names; a record with no :path, which a gateway before /v1/logs wrote, is a trace
// batch.  A path no row of x2db.otlpsignal names, or a body of no known type, leaves
// REQ.ok false.
void lib_otlp::In_HeadersMsg(lib_otlp::Otlpreq &req, x2::HeadersMsg &msg) {
    req.hdr = hdr_Getary(msg);
    tempstr path(lib_otlp::GetHeader(req.hdr, ":path"));
    lib_otlp::FOtlpsignal *signal = lib_otlp::SignalByHttppath(path != "" ? strptr(path) : strptr("/v1/traces"));
    ams::MsgHeader *payload = x2::GetHeadersPayload(msg);
    if (signal && payload) {
        req.signal = signal;
        lib_otlp::Payload_DispatchVoid(req, *payload);
    }
}

// A time marker, which the appender writes into a quiet stream (-markerms): it holds no batch.
void lib_otlp::In_TimeMarkerMsg(lib_otlp::Otlpreq &req, x2::TimeMarkerMsg &) {
    req.marker = true;
}

// The body x2gw's OTLP route stores: the export request as protobuf (PbufToReq).
void lib_otlp::Payload_PbufMsg(lib_otlp::Otlpreq &req, x2::PbufMsg &msg) {
    req.ok = lib_otlp::PbufToReq(x2::data_Getary(msg), *req.signal, req);
}

// A JSON body, which an older gateway or a writer of its own wrote (JsonToReq).
void lib_otlp::Payload_JsonMsg(lib_otlp::Otlpreq &req, x2::JsonMsg &msg) {
    req.ok = lib_otlp::JsonToReq(data_Getary(msg), *req.signal, req);
}

// A gzip body as received, which an older gateway wrote, with the media type and encoding the
// gateway judged in its headers (x2gw OtlpHeaderValue): inflated up to BatchMax, then decoded.
// Any other encoding or content-type leaves REQ.ok false.
void lib_otlp::Payload_RawMsg(lib_otlp::Otlpreq &req, x2::RawMsg &msg) {
    tempstr type(lib_otlp::GetHeader(req.hdr, "content-type"));
    bool isjson = type == "application/json";
    bool ispbuf = type == "application/x-protobuf";
    cstring body;
    bool ok = lib_otlp::GetHeader(req.hdr, "content-encoding") == "gzip" && (isjson || ispbuf);
    if (ok) {
        try {
            lib_gzip::Gunzip(algo::memptr_ToStrptr(x2::data_Getary(msg)), body, lib_otlp::BatchMax());
        } catch (algo_lib::ErrorX &) {
            ok = false;
        }
    }
    ok = ok && (isjson ? lib_otlp::JsonToReq(body, *req.signal, req)
                : lib_otlp::PbufToReq(algo::strptr_ToMemptr(body), *req.signal, req));
    req.ok = ok;
}

// Return whether USER, the part of a topic name before its first dot, names a user: 1 or more
// letters, digits, '-' and '_'.
static bool TopicUserQ(strptr user) {
    bool ret = elems_N(user) > 0;
    for (int i = 0; ret && i < elems_N(user); i++) {
        ret = algo_lib::AlphaCharQ(user[i]) || algo_lib::DigitCharQ(user[i]) || user[i] == '-' || user[i] == '_';
    }
    return ret;
}

// Return the signal whose records the Kafka topic TOPIC holds, NULL for none: the signal whose
// kafkatopic (otlp_spans, otlp_logs, otlp_metrics) is TOPIC, or is the rest of TOPIC after a
// user and a dot, as <user>.otlp_spans.  A reader of a topic stream sets Otlpreq.topic to it.
lib_otlp::FOtlpsignal *lib_otlp::TopicSignal(strptr topic) {
    int dot = algo::FindChar(topic, '.');
    lib_otlp::FOtlpsignal *ret = lib_otlp::ind_otlpsignal_kafkatopic_Find(topic);
    if (!ret && dot >= 0 && TopicUserQ(algo::FirstN(topic, dot))) {
        ret = lib_otlp::ind_otlpsignal_kafkatopic_Find(algo::RestFrom(topic, dot + 1));
    }
    return ret;
}

// Decode VALUE, the value of a Kafka record of the topic stream whose signal is REQ.topic, into
// REQ: OTLP JSON when its first byte is '{' (JsonToReq), else protobuf (PbufToReq), the two
// encodings of the otelcol kafka exporter (otlp_json, otlp_proto).  A record of a stream with
// no topic, which the route never writes, leaves REQ.ok false.
static void KafkaValue(lib_otlp::Otlpreq &req, strptr value) {
    if (req.topic && elems_N(value) > 0 && value[0] == '{') {
        req.ok = lib_otlp::JsonToReq(value, *req.topic, req);
    } else if (req.topic) {
        req.ok = lib_otlp::PbufToReq(algo::strptr_ToMemptr(value), *req.topic, req);
    }
}

// A Kafka record with no header: its value (KafkaValue).
void lib_otlp::In_RawMsg(lib_otlp::Otlpreq &req, x2::RawMsg &msg) {
    KafkaValue(req, algo::memptr_ToStrptr(x2::data_Getary(msg)));
}

// A Kafka record with headers, such as the exporter's otelcol.signal: its value (KafkaValue);
// REQ.hdr points at its headers.
void lib_otlp::In_NatsRecord(lib_otlp::Otlpreq &req, x2::NatsRecord &msg) {
    req.hdr = x2::hdr_Getary(msg);
    KafkaValue(req, x2::value_Getary(msg));
}

// Decode the record MSG of an OTLP stream, under its key when it is keyed (a trace record of
// a keyed stream carries its trace id) and its event time (x2::GetStoredBody), into REQ through
// dispatch lib_otlp.In, and return REQ.ok.  A record of x2gw's route names its signal; a Kafka
// record, which a Collector's kafka exporter writes to a topic, takes REQ.topic, the signal the
// caller sets for the stream (TopicSignal).  REQ.ok says the record held the export request of
// REQ.signal in REQ.traces, REQ.logs or REQ.metrics; REQ.marker says it was a time marker,
// which holds no batch.  REQ.hdr points into MSG.  The call first empties REQ but for
// REQ.topic, so a reader reuses one request for every record of a stream, and a record never
// merges into the one before it.
bool lib_otlp::GetRequest(ams::MsgHeader &msg, lib_otlp::Otlpreq &req) {
    req.signal = NULL;
    req.hdr = algo::strptr();
    req.marker = false;
    req.ok = false;
    otlppb::resource_spans_RemoveAll(req.traces);
    otlppb::resource_logs_RemoveAll(req.logs);
    otlppb::resource_metrics_RemoveAll(req.metrics);
    // a trace record of a keyed stream sits under its trace id (x2gw OtlpRecords)
    ams::MsgHeader *stored = x2::GetStoredBody(msg);
    if (stored) {
        lib_otlp::In_DispatchVoid(req, *stored);
    }
    return req.ok;
}

// Replace OUT with the OTLP JSON of the export request REQ holds, which GetRequest decoded,
// one line, through the tojson hook of its signal.  Return false for a REQ that holds no request (a time
// marker, or a record GetRequest refused), or one whose JSON passes BatchMax; OUT is then empty.
bool lib_otlp::ReqToJson(lib_otlp::Otlpreq &req, cstring &out) {
    lib_otlp::Pbconv conv;
    conv.req = &req;
    conv.out = &out;
    ch_RemoveAll(out);
    if (req.ok && req.signal) {
        lib_otlp::tojson_Call(*req.signal, conv);
    }
    if (!conv.ok) {
        ch_RemoveAll(out);
    }
    return conv.ok;
}

// Return the rows that declare the OTLP sink of PRINCIPAL into STREAM, one to a line, as the
// ssim text a /sys/req write takes: the x2db.dedup row of a window of dedupsec on STREAM, the
// x2db.dedupfld row that keys it on the record's header block (x2.HeadersMsg/hdr), whose
// :msgid pair x2gw makes one per message, and last the x2db.otlpsink row.  /sys/cmd applies
// them in that order, so a gateway that knows the sink knows its window, and x2gw's route
// judges every export to the stream against it.  An insert of a held key replaces the row,
// so a second write of the rows changes nothing.
tempstr lib_otlp::GetSinkRows(strptr principal, strptr stream) {
    x2db::Dedup dedup;
    dedup.path = stream;
    dedup.window = algo::UnDiff(i64(lib_otlp::_db.dedupsec) * algo::UNTIME_PER_SEC);
    x2db::Dedupfld dedupfld;
    dedupfld.dedupfld = tempstr() << stream << "@x2.HeadersMsg/hdr";
    x2db::Otlpsink row;
    row.principal = principal;
    row.stream = stream;
    tempstr ret;
    ret << dedup << eol << dedupfld << eol << row << eol;
    return ret;
}

// Append to OUT, one to a line, the x2cli commands that grant PRINCIPAL PERM on the sink
// STREAM (rw for a member, who reads its own stream; w for a bench writer).  SOLE first
// denies every principal what it inherits, so a member's stream is that member's alone;
// a bench stream stays open to the bench's readers.  Root passes every acl.  A rule
// replaces its earlier copy, so running the commands
// again changes nothing.
void lib_otlp::AddSinkAcl(strptr principal, strptr stream, strptr perm, bool sole, cstring &out) {
    tempstr acl(tempstr() << "acl " << algo::strptr_ToSsimWord(stream) << " -addperm:");
    if (sole) {
        out << acl << "all:-rwc\n";
    }
    out << acl << algo::strptr_ToSsimWord(tempstr() << principal << ":+" << perm) << "\n";
}

// Return the first token "x2-<id>.<secret>" in TEXT, the answer of user -create or token
// -create, or an empty string.  The id and the secret are base64, so a token runs to the
// next space, quote or line end.
tempstr lib_otlp::FindToken(strptr text) {
    tempstr ret;
    ind_beg(algo::Line_curs, line, text) {
        ind_beg(algo::Word_curs, word, line) {
            if (ret == "" && algo::StartsWithQ(word, "x2-") && algo::FindChar(word, '.') > 3 && word[elems_N(word) - 1] != '.') {
                ret = word;
            }
        }ind_end;
    }ind_end;
    return ret;
}

// Return the x2cli command that revokes TOKEN ("x2-<id>.<secret>") by its id.
tempstr lib_otlp::GetRevokeCmd(strptr token) {
    return tempstr() << "token " << algo::strptr_ToSsimWord(algo::Pathcomp(token, ".LL")) << " -del";
}
