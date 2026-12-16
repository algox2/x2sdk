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
// Header: include/otlptraf.h
//

#include "include/gen/otlptraf_gen.h"
#include "include/gen/otlptraf_gen.inl.h"
#include "include/lib_curl.h"

namespace otlptraf { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/otlptraf/broker.cpp
    //

    // Send one Produce request per connection of FDb.zd_connpend, carrying the batches of its
    // pending partitions for EXP.  Under -required_acks:0 the broker answers none, so the
    // request waits on the connection's zd_written until its bytes are written.  A request
    // that does not fit the out buffer fails EXP and adds no wait to it.
    void ProduceExport(otlptraf::FExport &exp);

    // Begin a nonblocking connect of CONN to its broker, ended by -timeout.
    void BeginConnect(otlptraf::FConn &conn);

    // Start the sending once every topic is known and the leader of each partition has a
    // connection through its handshake; give each partition its leader's connection.
    void KafkaReadyMaybe();

    // Read the ApiVersions answer of FDb.c_answer, a handshake step, and send the next step.
    //     (user-implemented function, prototype is in amc-generated header)
    // void KafkaIn_ApiVersionsResponse(kapicli::ApiVersionsResponse &msg); // dmmeta.dispatch_msg:otlptraf.KafkaIn/kapicli.ApiVersionsResponse

    // Read the Metadata answer of FDb.c_answer, a handshake step, and send the next step
    // unless OnMetadata asked again.
    // void KafkaIn_MetadataResponse(kapicli::MetadataResponse &msg); // dmmeta.dispatch_msg:otlptraf.KafkaIn/kapicli.MetadataResponse

    // Read the Produce answer of FDb.c_answer: the first partition error fails its export.
    // void KafkaIn_ProduceResponse(kapicli::ProduceResponse &msg); // dmmeta.dispatch_msg:otlptraf.KafkaIn/kapicli.ProduceResponse

    // Read the next answer of a connection: find its request by correlation id, decode the
    // answer by the request's API key and version, which the answer itself lacks, and
    // dispatch it (KafkaIn).  An answer that names no request or does not decode closes
    // the connection; else th_answer moves on to the next oldest request (ArmAnswer).
    // void cd_conn_read_Step(); // dmmeta.fstep:otlptraf.FDb.cd_conn_read

    // Close a connection whose read or write failed.
    // void cd_conn_eof_Step(); // dmmeta.fstep:otlptraf.FDb.cd_conn_eof

    // Write out what the out buffer of a connection holds; once it is empty, end the Produce
    // requests that wait only to be written (-required_acks:0), and arm th_answer for the
    // requests left (ArmAnswer).
    // void cd_conn_outflow_Step(); // dmmeta.fstep:otlptraf.FDb.cd_conn_outflow

    // Connect to the broker of -url, the first connection; its handshake opens the leaders,
    // and the last one through starts the sending.
    void OpenBootstrap();

    // -------------------------------------------------------------------
    // cpp/otlptraf/grpc.cpp
    //

    // Open the grpc framing: libcurl opens the connection with the first call, so the
    // sending starts at once.
    //     (user-implemented function, prototype is in amc-generated header)
    // void otlpframing_grpc_open(otlptraf::FDb &db); // x2db.otlpframing:grpc

    // Print the export EXP as the http framing prints it: one line of OTLP JSON.
    // void otlpframing_grpc_print(otlptraf::FExport &exp); // x2db.otlpframing:grpc

    // Call the Export rpc of the signal of EXP with its protobuf request in one GrpcFrame,
    // gzipped under -gzip, with what PrepCall gives each call.  An export that does not
    // become one GrpcFrame fails at once, with no call.
    // void otlpframing_grpc_start(otlptraf::FExport &exp); // x2db.otlpframing:grpc

    // -------------------------------------------------------------------
    // cpp/otlptraf/http.cpp
    //

    // Return the items that PB, the protobuf of an Export*ServiceResponse, rejects:
    // partial_success's first field.  The three response messages share that layout, so
    // the trace response reads each.  An empty answer, or a negative count, rejects none.
    i64 RejectedPbuf(algo::memptr pb);

    // Return the text of a failed http(s) call CALL, which otlptraf.fail prints: its url, status
    // and transport error, the Retry-After of an answer that has one, the items REJECTED, and the
    // answer's first 500 bytes.
    tempstr HttpFail(lib_curl::FCall &call, i64 rejected);

    // Set the answer fields of EXP from CALL, which a libcurl framing's done hook ends: code,
    // the HTTP status, and n_answer_byte, the bytes of the answer body.  A call that ends in a
    // transport error leaves both 0.  FinishExport counts them in report.otlptraf.
    void SetAnswer(otlptraf::FExport &exp, lib_curl::FCall &call);

    // Done hook of an http or promwrite export EXP, which CALL ends: the export passes on a 2xx
    // answer whose partialSuccess rejects no item (a 204's empty body rejects none); any other
    // answer or a transport error fails it with HttpFail's text.  Deletes CALL and finishes EXP.
    void OnHttpDone(otlptraf::FExport &exp, lib_curl::FCall &call);

    // Open the http framing: libcurl opens each connection with its first request, so the
    // sending starts at once.
    //     (user-implemented function, prototype is in amc-generated header)
    // void otlpframing_http_open(otlptraf::FDb &db); // x2db.otlpframing:http

    // Print the export EXP as one line of OTLP JSON: a -replay batch as its JSON, and a
    // protobuf export as lib_otlp decodes it, so the print checks the encoder against the decoder.
    // void otlpframing_http_print(otlptraf::FExport &exp); // x2db.otlpframing:http

    // Post the export EXP: its body, gzipped under -gzip, to its signal's path, with the
    // headers of OTEL_EXPORTER_OTLP_HEADERS.
    // void otlpframing_http_start(otlptraf::FExport &exp); // x2db.otlpframing:http

    // -------------------------------------------------------------------
    // cpp/otlptraf/kafka.cpp
    //

    // Append to BUF the hash input of the map ATTRS of N pairs: each pair, sorted by key, as
    // 0xf4, its key length-prefixed, then its value (HashValue).
    // cpp.recursion: a map nests at most lib_otlp's AnyValue depth bound, which the decoder holds.
    void HashAttrs(algo::ByteAry &buf, otlppb::KeyValue *attrs, int n);

    // Append to BUF the hash input of the value V, PRESENT when the pair holds one: a type
    // byte (0xf5 empty .. 0xff) and the value, as xhash's writeValueHash writes it.
    void HashValue(algo::ByteAry &buf, otlppb::AnyValue &v, bool present);

    // Keep the whole export as one part, or under -topic_from_attribute split it into one
    // part per resource with no key (unit export).
    //     (user-implemented function, prototype is in amc-generated header)
    // void otlpkafkaunit_export__split(otlptraf::Kafkapart &whole); // x2db.otlpkafkaunit:export

    // Split the export into one part per resource, keyed by its attributes (unit resource).
    // void otlpkafkaunit_resource_split(otlptraf::Kafkapart &whole); // x2db.otlpkafkaunit:resource

    // Split the export into one part per trace id (unit trace).
    // void otlpkafkaunit_trace_split(otlptraf::Kafkapart &whole); // x2db.otlpkafkaunit:trace

    // Add topic NAME to the run's topics, unless it is there or empty.
    void AddTopic(strptr name);

    // Pick for an unkeyed record of sticky_key: the topic's sticky partition, picked at
    // random for the first record of an export, avoiding the last export's when it can.
    //     (user-implemented function, prototype is in amc-generated header)
    // void kafkapartitioner_sticky_key_pick(otlptraf::Partpick &pick); // x2db.kafkapartitioner:sticky_key

    // Pick the topic's partitions in turn.
    // void kafkapartitioner_round_robin_pick(otlptraf::Partpick &pick); // x2db.kafkapartitioner:round_robin

    // Pick the partition with the fewest records in flight; a tie goes to the lowest index.
    // It scans the topic's partitions, the one pick whose cost grows with them.
    // void kafkapartitioner_least_backup_pick(otlptraf::Partpick &pick); // x2db.kafkapartitioner:least_backup

    // Map the key to a partition as sarama's default hasher does: FNV-1a 32 as a signed int,
    // mod the partitions, made positive.
    // void kafkahasher_sarama_compat_hash(otlptraf::Partpick &pick); // x2db.kafkahasher:sarama_compat

    // Map the key to a partition as Kafka's default partitioner does: murmur2, top bit cleared.
    // void kafkahasher_murmur2_hash(otlptraf::Partpick &pick); // x2db.kafkahasher:murmur2

    // Add a record of PART, whose value PART.value holds and whose key PART.key holds when
    // PART.haskey, with the run's headers.  Under -print, print it; else put it in its
    // partition's batch.  A record past -max_message_bytes fails the export.
    void AddRecord(otlptraf::Kafkapart &part);

    // One record of the part's TracesData, LogsData or MetricsData protobuf: the same bytes
    // as the Export*ServiceRequest, since both hold only field 1.
    //     (user-implemented function, prototype is in amc-generated header)
    // void otlpkafkaenc_otlp_proto_encode(otlptraf::Kafkapart &part); // x2db.otlpkafkaenc:otlp_proto

    // One record of the part's OTLP JSON.
    // void otlpkafkaenc_otlp_json_encode(otlptraf::Kafkapart &part); // x2db.otlpkafkaenc:otlp_json

    // Print the records of the export EXP, one otlptraf.record line each, and send nothing.
    // An export that builds no records (exp.err: a -replay batch that does not convert, or a
    // signal with no -partition row) prints otlptraf.fail and raises the exit code.
    // void otlpframing_kafka_print(otlptraf::FExport &exp); // x2db.otlpframing:kafka

    // Write the export EXP as records: build them, then send one Produce request per leader.
    // An export with no record, or one whose record failed, ends here.
    // void otlpframing_kafka_start(otlptraf::FExport &exp); // x2db.otlpframing:kafka

    // Resolve the kafka flags once: the -encoding, -partition, -partitioner and -hasher rows,
    // the codec, the -record_headers, and the topics of the run: -topic or each signal's
    // kafkatopic, the -topic_from_metadata_key header, and the -topic_from_attribute string
    // of each synthetic or -replay resource.
    void KafkaSetup();

    // Open the kafka framing: resolve the flags and the topics, and connect to the broker of
    // -url (OpenBootstrap).
    //     (user-implemented function, prototype is in amc-generated header)
    // void otlpframing_kafka_open(otlptraf::FDb &db); // x2db.otlpframing:kafka

    // -------------------------------------------------------------------
    // cpp/otlptraf/main.cpp
    //

    // Count the items of an export of each signal in its counter of report.otlptraf.
    //     (user-implemented function, prototype is in amc-generated header)
    // void otlpsignal_traces_count(otlptraf::FExport &exp); // x2db.otlpsignal:traces

    // Add the items of EXP to report.otlptraf.n_log.
    // void otlpsignal_logs_count(otlptraf::FExport &exp); // x2db.otlpsignal:logs

    // Add the items of EXP to report.otlptraf.n_metric.
    // void otlpsignal_metrics_count(otlptraf::FExport &exp); // x2db.otlpsignal:metrics

    // Start no more exports: -max or -dur is reached, or the transport is gone.
    void Stop();

    // Note that the request of the export EXP goes out now, its body built: its latency
    // starts here, so it leaves out the build.
    void BeginSend(otlptraf::FExport &exp);

    // End the export EXP: time it when REACHED (its server answered), count its answer's
    // status and, when it passes, its answer bytes; count it as passed when FAIL is empty and
    // REJECTED is 0, else print FAIL (the first few) and count it as failed; free it.  The
    // framing's done hook sets EXP's code and n_answer_byte.  Under -rate:0 th_send runs
    // again at once and starts the next export.
    void FinishExport(otlptraf::FExport &exp, bool reached, i64 rejected, strptr fail);

    // Start th_send, once the framing's transport is ready; the first tick sets the run's
    // start time.
    void StartSending();

    // Give REQ, an export's call over http(s) or grpc(s), what every such call carries: the
    // header lines LoadHeaders kept, the TLS files, and the timeouts.
    void PrepCall(lib_curl::FRequest &req);

    // Return the value of header NAME of the lines LoadHeaders kept, matched without case,
    // as the Collector's client metadata holds the headers of a request; empty when absent.
    tempstr GetHeader(strptr name);
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:otlptraf

    // -------------------------------------------------------------------
    // cpp/otlptraf/otlp.cpp
    //

    // Return a 64-bit hash of X: a SplitMix64 step, so ids that come from a counter spread
    // over every bit.
    u64 Mix(u64 x);

    // Read -replay: one OTLP JSON batch per line, whose top key names its row of
    // x2db.otlpsignal (resourceSpans, resourceLogs, resourceMetrics); blank lines are skipped.
    // A line that does not parse, or names no signal or more than one, stops the run, naming
    // the line.
    void LoadReplay();

    // Write a synthetic export of each signal into FDb.body and set its items and units:
    // -batch traces of -spans spans each.
    //     (user-implemented function, prototype is in amc-generated header)
    // void otlpsignal_traces_synth(otlptraf::FExport &exp); // x2db.otlpsignal:traces

    // Write a synthetic logs export into FDb.body and set its items and units, one per record.
    // void otlpsignal_logs_synth(otlptraf::FExport &exp); // x2db.otlpsignal:logs

    // Write a synthetic metrics export into FDb.body and set its items and units, one per metric.
    // void otlpsignal_metrics_synth(otlptraf::FExport &exp); // x2db.otlpsignal:metrics

    // Set BODY to the next export's body, and EXP to its signal and items.  JSON is set when
    // the body is OTLP JSON (a -replay batch), else it is protobuf.
    void NextBody(cstring &body, bool &json, otlptraf::FExport &exp);

    // -------------------------------------------------------------------
    // cpp/otlptraf/prom.cpp
    //

    // Open the promwrite framing: find the codec of the body (FDb.p_codec), snappy or under -gzip
    // gzip; libcurl opens each connection with its first request, so the sending starts at once.
    //     (user-implemented function, prototype is in amc-generated header)
    // void otlpframing_promwrite_open(otlptraf::FDb &db); // x2db.otlpframing:promwrite

    // Print the request EXP as hex of its protobuf before the codec, one line, the input of
    // pbapi -decode -msg:prompb.WriteRequest.
    // void otlpframing_promwrite_print(otlptraf::FExport &exp); // x2db.otlpframing:promwrite

    // Post the request EXP in one Snappy block (gzip under -gzip) with the headers of a
    // remote_write 1.0 client and those PrepCall adds.
    // void otlpframing_promwrite_start(otlptraf::FExport &exp); // x2db.otlpframing:promwrite
}
