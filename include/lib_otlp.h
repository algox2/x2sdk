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
// Header: include/lib_otlp.h
//

#include "include/gen/lib_otlp_gen.h"
#include "include/gen/lib_otlp_gen.inl.h"
#include "include/lib_json.h"

namespace lib_otlp { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_otlp/jsonpb.cpp -- OTLP schema rows stated to lib_pb's JSON read
    //

    // State the messages of the signals' requests to lib_pb's JSON read, one field at a time,
    // from the rows of dmmeta.fpbuf, fpbufjson, fpbufcase, pmaskfld_member and fpbufalways and
    // pbapidb.fpbufsub, in the namespaces of ReadNsSet.  JsonToPbuf calls it on its first call.
    // A pb_type with no JSON read, or a message field whose message has no field, is a named error.
    void JsonpbInit();

    // Replace PB with the protobuf export request of SIGNAL, a row of x2db.otlpsignal, that the
    // OTLP JSON text JSON holds (lib_pb::JsonToPbuf).  Return false for text past BatchMax, text
    // that is no JSON object, or a value its field's reader refuses; PB is then empty.  A key of
    // no field of the request, such as the resource array of another signal, is skipped, so such
    // text reads as an empty request.
    bool JsonToPbuf(strptr json, lib_otlp::FOtlpsignal &signal, algo::ByteAry &pb);

    // -------------------------------------------------------------------
    // cpp/lib_otlp/lib_otlp.cpp
    //

    // Return the HTTP header lines ("Key: value", one per line) that OTEL_EXPORTER_OTLP_HEADERS
    // asks an exporter to send: k=v pairs split on ',', the value percent-decoded, as the
    // OpenTelemetry SDKs read it.  A pair with no '=', a key that is no HTTP token, or a decoded
    // value that holds a control byte (a %0A would start a header of its own) stops the run.
    tempstr ExportHeaders();

    // Return the signal whose export rpc has OTLP/HTTP path PATH, NULL for none.
    lib_otlp::FOtlpsignal *SignalByHttppath(strptr path);

    // Return the header NAME of the canonical header block HDR (any case), or empty.
    tempstr GetHeader(strptr hdr, strptr name);

    // Return the most bytes a batch takes as text: 16 MiB, inflated, as JSON text, or as the JSON
    // its protobuf becomes.  A gateway record holds at most a few MB of gzip, so an exporter's
    // batch stays far below it.  The JSON read (JsonToPbuf) keeps no tree, so its memory is the
    // protobuf it writes, which is shorter than the text.
    i64 BatchMax();

    // Replace OUT with the OTLP JSON of PB, the export request of SIGNAL, a row of x2db.otlpsignal
    // (PbufToReq, ReqToJson).  Return false for a batch that does not decode within algo_lib's wire
    // depth and allocation bounds, one that holds no resource, or one whose JSON passes BatchMax;
    // OUT is then empty.
    bool PbufToJson(algo::memptr pb, lib_otlp::FOtlpsignal &signal, cstring &out);

    // Print CONV.req->traces as OTLP JSON into CONV.out, up to BatchMax; CONV.ok says it held.
    //     (user-implemented function, prototype is in amc-generated header)
    // void otlpsignal_traces_tojson(lib_otlp::Pbconv &conv); // x2db.otlpsignal:traces

    // Print CONV.req->logs as OTLP JSON into CONV.out, up to BatchMax; CONV.ok says it held.
    // void otlpsignal_logs_tojson(lib_otlp::Pbconv &conv); // x2db.otlpsignal:logs

    // Print CONV.req->metrics as OTLP JSON into CONV.out, up to BatchMax; CONV.ok says it held.
    // void otlpsignal_metrics_tojson(lib_otlp::Pbconv &conv); // x2db.otlpsignal:metrics

    // Decode the protobuf CONV.pb into CONV.req->traces.  CONV.ok says it decoded and holds a resource.
    // void otlpsignal_traces_toreq(lib_otlp::Pbconv &conv); // x2db.otlpsignal:traces

    // Decode the protobuf CONV.pb into CONV.req->logs.  CONV.ok says it decoded and holds a resource.
    // void otlpsignal_logs_toreq(lib_otlp::Pbconv &conv); // x2db.otlpsignal:logs

    // Decode the protobuf CONV.pb into CONV.req->metrics.  CONV.ok says it decoded and holds a resource.
    // void otlpsignal_metrics_toreq(lib_otlp::Pbconv &conv); // x2db.otlpsignal:metrics

    // Decode the protobuf export request PB of SIGNAL, a row of x2db.otlpsignal, into REQ through
    // the row's toreq hook, and set REQ.signal.  Return false for a request that does not decode
    // within algo_lib's wire depth and allocation bounds, or one that holds no resource, which no
    // exporter sends (an empty body decodes as an empty request).
    bool PbufToReq(algo::memptr pb, lib_otlp::FOtlpsignal &signal, lib_otlp::Otlpreq &req);

    // Decode the OTLP JSON text TEXT as the export request of SIGNAL into REQ: its protobuf
    // (JsonToPbuf), decoded as a protobuf record is (PbufToReq), and set REQ.signal.  Return false
    // for text past BatchMax, text that is no JSON object, a value its field refuses (a field of
    // the wrong type, an id that is no hex), or a request that holds no resource of SIGNAL.
    bool JsonToReq(strptr text, lib_otlp::FOtlpsignal &signal, lib_otlp::Otlpreq &req);

    // Decode the OTLP batch of the record MSG, an x2.HeadersMsg around the body (dispatch
    // lib_otlp.Payload), into REQ, the typed export request of the signal whose path the header
    // :path names; a record with no :path, which a gateway before /v1/logs wrote, is a trace
    // batch.  A path no row of x2db.otlpsignal names, or a body of no known type, leaves
    // REQ.ok false.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_HeadersMsg(lib_otlp::Otlpreq &req, x2::HeadersMsg &msg); // dmmeta.dispatch_msg:lib_otlp.In/x2.HeadersMsg

    // A time marker, which the appender writes into a quiet stream (-markerms): it holds no batch.
    // void In_TimeMarkerMsg(lib_otlp::Otlpreq &req, x2::TimeMarkerMsg &); // dmmeta.dispatch_msg:lib_otlp.In/x2.TimeMarkerMsg

    // The body x2gw's OTLP route stores: the export request as protobuf (PbufToReq).
    // void Payload_PbufMsg(lib_otlp::Otlpreq &req, x2::PbufMsg &msg); // dmmeta.dispatch_msg:lib_otlp.Payload/x2.PbufMsg

    // A JSON body, which an older gateway or a writer of its own wrote (JsonToReq).
    // void Payload_JsonMsg(lib_otlp::Otlpreq &req, x2::JsonMsg &msg); // dmmeta.dispatch_msg:lib_otlp.Payload/x2.JsonMsg

    // A gzip body as received, which an older gateway wrote, with the media type and encoding the
    // gateway judged in its headers (x2gw OtlpHeaderValue): inflated up to BatchMax, then decoded.
    // Any other encoding or content-type leaves REQ.ok false.
    // void Payload_RawMsg(lib_otlp::Otlpreq &req, x2::RawMsg &msg); // dmmeta.dispatch_msg:lib_otlp.Payload/x2.RawMsg

    // Return the signal whose records the Kafka topic TOPIC holds, NULL for none: the signal whose
    // kafkatopic (otlp_spans, otlp_logs, otlp_metrics) is TOPIC, or is the rest of TOPIC after a
    // user and a dot, as <user>.otlp_spans.  A reader of a topic stream sets Otlpreq.topic to it.
    lib_otlp::FOtlpsignal *TopicSignal(strptr topic);

    // A Kafka record with no header: its value (KafkaValue).
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_RawMsg(lib_otlp::Otlpreq &req, x2::RawMsg &msg); // dmmeta.dispatch_msg:lib_otlp.In/x2.RawMsg

    // A Kafka record with headers, such as the exporter's otelcol.signal: its value (KafkaValue);
    // REQ.hdr points at its headers.
    // void In_NatsRecord(lib_otlp::Otlpreq &req, x2::NatsRecord &msg); // dmmeta.dispatch_msg:lib_otlp.In/x2.NatsRecord

    // Decode the record MSG of an OTLP stream, under its key when it is keyed (a trace record of
    // a keyed stream carries its trace id) and its event time (x2::GetStoredBody), into REQ through
    // dispatch lib_otlp.In, and return REQ.ok.  A record of x2gw's route names its signal; a Kafka
    // record, which a Collector's kafka exporter writes to a topic, takes REQ.topic, the signal the
    // caller sets for the stream (TopicSignal).  REQ.ok says the record held the export request of
    // REQ.signal in REQ.traces, REQ.logs or REQ.metrics; REQ.marker says it was a time marker,
    // which holds no batch.  REQ.hdr points into MSG.  The call first empties REQ but for
    // REQ.topic, so a reader reuses one request for every record of a stream, and a record never
    // merges into the one before it.
    bool GetRequest(ams::MsgHeader &msg, lib_otlp::Otlpreq &req);

    // Replace OUT with the OTLP JSON of the export request REQ holds, which GetRequest decoded,
    // one line, through the tojson hook of its signal.  Return false for a REQ that holds no request (a time
    // marker, or a record GetRequest refused), or one whose JSON passes BatchMax; OUT is then empty.
    bool ReqToJson(lib_otlp::Otlpreq &req, cstring &out);

    // Return the rows that declare the OTLP sink of PRINCIPAL into STREAM, one to a line, as the
    // ssim text a /sys/req write takes: the x2db.dedup row of a window of dedupsec on STREAM, the
    // x2db.dedupfld row that keys it on the record's header block (x2.HeadersMsg/hdr), whose
    // :msgid pair x2gw makes one per message, and last the x2db.otlpsink row.  /sys/cmd applies
    // them in that order, so a gateway that knows the sink knows its window, and x2gw's route
    // judges every export to the stream against it.  An insert of a held key replaces the row,
    // so a second write of the rows changes nothing.
    tempstr GetSinkRows(strptr principal, strptr stream);

    // Append to OUT, one to a line, the x2cli commands that grant PRINCIPAL PERM on the sink
    // STREAM (rw for a member, who reads its own stream; w for a bench writer).  SOLE first
    // denies every principal what it inherits, so a member's stream is that member's alone;
    // a bench stream stays open to the bench's readers.  Root passes every acl.  A rule
    // replaces its earlier copy, so running the commands
    // again changes nothing.
    void AddSinkAcl(strptr principal, strptr stream, strptr perm, bool sole, cstring &out);

    // Return the first token "x2-<id>.<secret>" in TEXT, the answer of user -create or token
    // -create, or an empty string.  The id and the secret are base64, so a token runs to the
    // next space, quote or line end.
    tempstr FindToken(strptr text);

    // Return the x2cli command that revokes TOKEN ("x2-<id>.<secret>") by its id.
    tempstr GetRevokeCmd(strptr token);

    // -------------------------------------------------------------------
    // cpp/lib_otlp/split.cpp -- split an export request into requests of a bounded size
    //

    // Return true when a split of an export of SIGNAL with BYTRACE (Split.bytrace) keys its
    // requests: a trace export grouped by trace; a caller that keys gives up a key's room first.
    bool SplitKeysQ(lib_otlp::FOtlpsignal &signal, bool bytrace);

    // Split PB, the export request of SIGNAL, a row of x2db.otlpsignal, into SPLIT.out: requests
    // of at most SPLIT.limit bytes, each a length-delimited value, which together hold every item
    // of PB that fits one, a metric's data points split across copies of the metric; count each
    // item (data point of a metric) that does not in SPLIT.nreject.  SPLIT.outkey holds each
    // request's key.  With SPLIT.bytrace, a trace export's requests each hold the spans of one
    // trace, keyed by its trace id (SpanTraceKey), the traces in the order the export first names
    // each; any other export's requests hold its items in order, keyed by none.  Return false, with
    // SPLIT.error, when a level of PB the split reads does not decode (lib_otlp.bad_export), whatever
    // an item's size, or the requests pass lib_otlp::BatchMax (lib_otlp.batch_max); SPLIT.out then
    // holds no complete split.
    // Grouping costs a hash per span and a copy of each resource's and scope's fields per scope.
    bool SplitRequest(algo::memptr pb, lib_otlp::FOtlpsignal &signal, lib_otlp::Split &split);
}
