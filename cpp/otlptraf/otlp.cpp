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
// Source: cpp/otlptraf/otlp.cpp
//
// The exports otlptraf sends: synthetic trace, log and metric exports built once as otlppb
// messages and stamped anew per export, and -replay batches of OTLP JSON with their ids
// rewritten per pass.  Each export leaves here as its body: protobuf, or a batch's JSON.

#include "include/algo.h"
#include "include/otlptraf.h"
#include "include/gen/otlppb_gen.h"
#include "include/gen/otlppb_gen.inl.h"
#include "include/lib_json.h"
#include "include/lib_otlp.h"

// Return a 64-bit hash of X: a SplitMix64 step, so ids that come from a counter spread
// over every bit.
u64 otlptraf::Mix(u64 x) {
    return algo::Mix64(x + 0x9e3779b97f4a7c15ULL);
}

// -----------------------------------------------------------------------------

// Set OUT to an id of N bytes: the big-endian bytes of HI, then of LO when N is 16.
static void SetId(algo::ByteAry &out, u64 hi, u64 lo, int n) {
    u64 be[2] = {htobe64(hi), htobe64(lo)};
    ary_Setary(out, algo::memptr((u8*)be, n));
}

// Set KV to the string attribute KEY of VALUE.
static void SetAttr(otlppb::KeyValue &kv, strptr key, strptr value) {
    kv.key = key;
    string_value_Set(kv.value, value);
    value_SetPresent(kv);
}

// Add the -attr_size attribute otlptraf.attr to an item's ATTRIBUTES owner, when -attr_size is not 0.
template<class T> static void AddAttrMaybe(T &item) {
    if (ch_N(otlptraf::_db.attr) > 0) {
        SetAttr(attributes_Alloc(item), "otlptraf.attr", otlptraf::_db.attr);
    }
}

// Read OUT from the msg of row KEY of x2db.otlpsynth with READ, the generated reader of
// OUT's message.  A missing row, or a msg READ refuses, stops the run.
template<class T> static void ReadSynth(T &out, strptr key, bool (*read)(T &, algo::strptr)) {
    otlptraf::FOtlpsynth *synth = otlptraf::ind_otlpsynth_Find(key);
    vrfy(synth && read(out, synth->msg), tempstr() << "otlptraf: a row of x2db.otlpsynth is missing or does not read"
         << Keyval("otlpsynth", key));
}

// Set the resource of RES and the scope of SCOPE, the one resource and scope of every
// synthetic export, from rows resource and scope of x2db.otlpsynth.
template<class R, class S> static void SetOwners(R &res, S &scope) {
    ReadSynth(res.resource, "resource", otlppb::Resource_ReadStrptrMaybe);
    resource_SetPresent(res);
    ReadSynth(scope.scope, "scope", otlppb::InstrumentationScope_ReadStrptrMaybe);
    scope_SetPresent(scope);
}

// Return a new span id: never zero, which OTLP reads as no span.
static u64 NewSpanId() {
    u64 ret = 0;
    while (ret == 0) {
        ret = otlptraf::Mix(otlptraf::_db.salt ^ ++otlptraf::_db.next_id);
    }
    return ret;
}

// Return the time of the items of a synthetic export, in nanoseconds since the epoch:
// -time, or the clock when it is empty.
static u64 SpanTime() {
    u64 ret = otlptraf::_db.cmdline.time.value;
    return ret != 0 ? ret : algo::CurrUnTime().value;
}

// Set OUT to the synthetic ExportTraceServiceRequest: -batch traces of -spans spans each,
// a span.root row of x2db.otlpsynth and span.child rows, its children, all starting at
// SpanTime, each with the -attr_size attribute.  The first call builds FDb.trace_req; each call then sets the
// ids and times of its spans and encodes it, so an export allocates nothing.  Return
// its spans.
static u32 EncodeTraces(algo::ByteAry &out) {
    otlptraf::FDb &db = otlptraf::_db;
    otlppb::ExportTraceServiceRequest &req = db.trace_req;
    if (resource_spans_N(req) == 0) {
        otlppb::ResourceSpans &res = resource_spans_Alloc(req);
        otlppb::ScopeSpans &scope = scope_spans_Alloc(res);
        SetOwners(res, scope);
        frep_(i, db.cmdline.batch * db.cmdline.spans) {
            otlppb::Span &span = spans_Alloc(scope);
            ReadSynth(span, i % db.cmdline.spans == 0 ? "span.root" : "span.child", otlppb::Span_ReadStrptrMaybe);
            AddAttrMaybe(span);
        }
    }
    otlppb::ScopeSpans &scope = scope_spans_qFind(resource_spans_qFind(req, 0), 0);
    u64 now = SpanTime();
    u64 trace_lo = 0;
    u64 root = 0;
    ind_beg(otlppb::ScopeSpans_spans_curs, span, scope) {
        u32 i = u32(ind_curs(span).index % db.cmdline.spans);
        trace_lo = i == 0 ? ++db.next_id : trace_lo;
        u64 id = NewSpanId();
        root = i == 0 ? id : root;
        SetId(span.trace_id, db.salt, trace_lo, 16);
        SetId(span.span_id, id, 0, 8);
        if (i > 0) {
            SetId(span.parent_span_id, root, 0, 8);
        }
        span.start_time_unix_nano = now + u64(i) * 1000;
        span.end_time_unix_nano = now + 1000000;
    }ind_end;
    ary_RemoveAll(out);
    otlppb::ExportTraceServiceRequest_PbufEncode(out, req);
    return spans_N(scope);
}

// Set OUT to the synthetic ExportLogsServiceRequest: -batch log records, the logrecord row
// of x2db.otlpsynth, each of its own trace and span, with the -attr_size attribute.  The first call builds
// FDb.logs_req; each call then sets the times and ids of its records.  Return its records.
static u32 EncodeLogs(algo::ByteAry &out) {
    otlptraf::FDb &db = otlptraf::_db;
    otlppb::ExportLogsServiceRequest &req = db.logs_req;
    if (resource_logs_N(req) == 0) {
        otlppb::ResourceLogs &res = resource_logs_Alloc(req);
        otlppb::ScopeLogs &scope = scope_logs_Alloc(res);
        SetOwners(res, scope);
        frep_(i, db.cmdline.batch) {
            otlppb::LogRecord &rec = log_records_Alloc(scope);
            ReadSynth(rec, "logrecord", otlppb::LogRecord_ReadStrptrMaybe);
            AddAttrMaybe(rec);
        }
    }
    otlppb::ScopeLogs &scope = scope_logs_qFind(resource_logs_qFind(req, 0), 0);
    u64 now = SpanTime();
    ind_beg(otlppb::ScopeLogs_log_records_curs, rec, scope) {
        rec.time_unix_nano = now;
        rec.observed_time_unix_nano = now;
        SetId(rec.trace_id, db.salt, ++db.next_id, 16);
        SetId(rec.span_id, NewSpanId(), 0, 8);
    }ind_end;
    ary_RemoveAll(out);
    otlppb::ExportLogsServiceRequest_PbufEncode(out, req);
    return log_records_N(scope);
}

// Set OUT to the synthetic ExportMetricsServiceRequest: -batch metrics, each of one data
// point at SpanTime with the -attr_size attribute.  Metric i is row metric.gauge,
// metric.sum or metric.histogram of x2db.otlpsynth as i mod 3 picks, its name ends in
// .<i/3>, and its values come from the id counter, so -seed and -time
// fix every byte.  The first call builds FDb.metrics_req; each call then sets the times
// and values of its points.  Return its metrics.
static u32 EncodeMetrics(algo::ByteAry &out) {
    otlptraf::FDb &db = otlptraf::_db;
    otlppb::ExportMetricsServiceRequest &req = db.metrics_req;
    if (resource_metrics_N(req) == 0) {
        otlppb::ResourceMetrics &res = resource_metrics_Alloc(req);
        otlppb::ScopeMetrics &scope = scope_metrics_Alloc(res);
        SetOwners(res, scope);
        frep_(i, db.cmdline.batch) {
            static const char *kind[3] = {"metric.gauge", "metric.sum", "metric.histogram"};
            otlppb::Metric &metric = metrics_Alloc(scope);
            ReadSynth(metric, kind[i % 3], otlppb::Metric_ReadStrptrMaybe);
            metric.name << "." << i / 3;
            if (gauge_PresentQ(metric)) {
                AddAttrMaybe(data_points_qFind(metric.gauge, 0));
            } else if (sum_PresentQ(metric)) {
                AddAttrMaybe(data_points_qFind(metric.sum, 0));
            } else {
                AddAttrMaybe(data_points_qFind(metric.histogram, 0));
            }
        }
    }
    otlppb::ScopeMetrics &scope = scope_metrics_qFind(resource_metrics_qFind(req, 0), 0);
    u64 now = SpanTime();
    ind_beg(otlppb::ScopeMetrics_metrics_curs, metric, scope) {
        u64 n = ++db.next_id;
        u32 kind = u32(ind_curs(metric).index % 3);
        if (kind == 0) {
            otlppb::NumberDataPoint &point = data_points_qFind(metric.gauge, 0);
            point.start_time_unix_nano = now;
            point.time_unix_nano = now + 1000000;
            as_double_Set(point, double(n % 1000) / 8);
        } else if (kind == 1) {
            otlppb::NumberDataPoint &point = data_points_qFind(metric.sum, 0);
            point.start_time_unix_nano = now;
            point.time_unix_nano = now + 1000000;
            as_int_Set(point, i64(n));
        } else {
            // bucket b holds n+b values
            otlppb::HistogramDataPoint &point = data_points_qFind(metric.histogram, 0);
            point.start_time_unix_nano = now;
            point.time_unix_nano = now + 1000000;
            point.count = 0;
            frep_(b, 4) {
                bucket_counts_qFind(point, b) = n + b;
                point.count += n + b;
            }
            sum_Set(point, double(point.count) * 25);
        }
    }ind_end;
    ary_RemoveAll(out);
    otlppb::ExportMetricsServiceRequest_PbufEncode(out, req);
    return metrics_N(scope);
}

// -----------------------------------------------------------------------------

// XOR the hex digits of every traceId, spanId and parentSpanId value below NODE, an
// OTLP JSON tree, with the digits of K: digit d takes digit d % 16 of K[d / 16].  Digit d
// of every id takes digit d of K, so a span id and a parent span id that were equal stay
// equal, a log's ids still name its span, and distinct ids stay distinct.
// cpp.recursion: the walk stops at depth 32; in lib_json's tree, where each object, field
// and array is a node, a span's id field sits at depth 10 and a metric exemplar's at 18, so a
// deeper node, which only a hostile file holds, keeps its ids.
static void RewriteIds(lib_json::FNode &node, u64 *k) {
    bool id = node.type == lib_json_FNode_type_field && c_child_N(node) == 1
        && (node.value == "traceId" || node.value == "spanId" || node.value == "parentSpanId");
    if (id) {
        cstring &hex = c_child_Find(node, 0)->value;
        u8 digit = 0;
        for (int d = 0; d < ch_N(hex) && d < 32 && algo::ParseHex1(u8(hex.ch_elems[d]), digit); d++) {
            hex.ch_elems[d] = "0123456789abcdef"[digit ^ ((k[d / 16] >> (4 * (d % 16))) & 15)];
        }
    }
    ind_beg(lib_json::node_c_child_curs, child, node) if (node.depth < 32) {
        RewriteIds(child, k);
    }ind_end;
}

// Return the items of ROOT, an OTLP JSON batch of SIGNAL: the elements of each item array
// of each scope of each resource, by the keys x2db.otlpsignal gives.
static u32 CountItems(lib_json::FNode *root, otlptraf::FOtlpsignal &signal) {
    u32 ret = 0;
    lib_json::FNode *res_ary = lib_json::node_GetArray(root, signal.top);
    if (res_ary) {
        ind_beg(lib_json::node_c_child_curs, res, *res_ary) {
            lib_json::FNode *scope_ary = lib_json::node_GetArray(&res, signal.scope);
            if (scope_ary) {
                ind_beg(lib_json::node_c_child_curs, scope, *scope_ary) {
                    lib_json::FNode *item_ary = lib_json::node_GetArray(&scope, signal.item);
                    ret += item_ary ? c_child_N(*item_ary) : 0;
                }ind_end;
            }
        }ind_end;
    }
    return ret;
}

// Read -replay: one OTLP JSON batch per line, whose top key names its row of
// x2db.otlpsignal (resourceSpans, resourceLogs, resourceMetrics); blank lines are skipped.
// A line that does not parse, or names no signal or more than one, stops the run, naming
// the line.
void otlptraf::LoadReplay() {
    otlptraf::FDb &db = otlptraf::_db;
    strptr path = db.cmdline.replay;
    vrfy(algo::FileQ(path), tempstr() << "otlptraf: the -replay file does not exist" << Keyval("replay", path));
    int lineno = 0;
    ind_beg(algo::FileLine_curs, line, path) {
        lineno++;
        strptr text = algo::Trimmed(line);
        if (elems_N(text) > 0) {
            lib_json::FParser parser;
            lib_json::JsonParse(parser, text);
            lib_json::JsonParse(parser, "");
            bool ok = lib_json::JsonParseOkQ(parser) && parser.root_node;
            otlptraf::FOtlpsignal *found = NULL;
            int n_found = 0;
            ind_beg(otlptraf::_db_otlpsignal_curs, signal, db) if (ok && lib_json::node_GetArray(parser.root_node, signal.top)) {
                found = &signal;
                n_found++;
            }ind_end;
            vrfy(n_found == 1, tempstr() << "otlptraf: a -replay line is no OTLP JSON batch of one signal"
                 << Keyval("replay", path) << Keyval("line", lineno));
            otlptraf::Replay &replay = otlptraf::replay_Alloc();
            replay.text = text;
            replay.p_otlpsignal = found;
            replay.n_item = found ? CountItems(parser.root_node, *found) : 0;
        }
    }ind_end;
    vrfy(otlptraf::replay_N() > 0, tempstr() << "otlptraf: the -replay file holds no batch" << Keyval("replay", path));
}

// Write a synthetic export of each signal into FDb.body and set its items and units:
// -batch traces of -spans spans each.
void otlptraf::otlpsignal_traces_synth(otlptraf::FExport &exp) {
    exp.n_item = EncodeTraces(otlptraf::_db.body);
    exp.n_unit = otlptraf::_db.cmdline.batch;
}

// Write a synthetic logs export into FDb.body and set its items and units, one per record.
void otlptraf::otlpsignal_logs_synth(otlptraf::FExport &exp) {
    exp.n_item = EncodeLogs(otlptraf::_db.body);
    exp.n_unit = exp.n_item;
}

// Write a synthetic metrics export into FDb.body and set its items and units, one per metric.
void otlptraf::otlpsignal_metrics_synth(otlptraf::FExport &exp) {
    exp.n_item = EncodeMetrics(otlptraf::_db.body);
    exp.n_unit = exp.n_item;
}

// Set BODY to the next export's body, and EXP to its signal and items.  JSON is set when
// the body is OTLP JSON (a -replay batch), else it is protobuf.
void otlptraf::NextBody(cstring &body, bool &json, otlptraf::FExport &exp) {
    otlptraf::FDb &db = otlptraf::_db;
    if (otlptraf::replay_N() > 0) {
        if (db.i_replay == 0) {
            db.pass++;
        }
        otlptraf::Replay &replay = otlptraf::replay_qFind(db.i_replay);
        db.i_replay = (db.i_replay + 1) % otlptraf::replay_N();
        lib_json::FParser parser;
        lib_json::JsonParse(parser, replay.text);
        lib_json::JsonParse(parser, "");
        u64 key = db.salt ^ otlptraf::Mix(db.pass);
        u64 k[2] = {otlptraf::Mix(key), otlptraf::Mix(key ^ 0x5bd1e9955bd1e995ULL)};
        RewriteIds(*parser.root_node, k);
        ch_RemoveAll(body);
        lib_json::JsonSerialize(parser.root_node, body);
        exp.p_otlpsignal = replay.p_otlpsignal;
        exp.n_item = replay.n_item;
        // -batch shapes no replay line, so each of its items is a unit
        exp.n_unit = replay.n_item;
        json = true;
    } else {
        algo::ByteAry &buf = db.body; // ary_RemoveAll keeps its memory, sized by the last export
        exp.p_otlpsignal = db.p_signal;
        otlptraf::synth_Call(*db.p_signal, exp);
        body = algo::strptr((char*)buf.ary_elems, buf.ary_n);
        json = false;
    }
}
