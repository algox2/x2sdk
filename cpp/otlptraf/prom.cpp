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
// Source: cpp/otlptraf/prom.cpp
//
// The promwrite framing, x2db.otlpframing:promwrite: each export is one Prometheus remote_write
// 1.0 request, as a Prometheus server sends it.
// - -url:prom://host:port[/path] posts to http://host:port<path>, proms:// to https://;
//   the path is /api/v1/write when the URL names none.
// - The request is a synthetic prompb.WriteRequest, built once from rows prom.series and
//   prom.metadata of x2db.otlpsynth: -batch series of -samples samples, or under -metadata
//   -batch metadata entries and no series, as Prometheus sends metadata in requests of their
//   own.  Request i stamps sample k of series s at T + (i * -samples + k) seconds with value
//   s * 1000 + i * -samples + k, so each request continues the series of the one before and a
//   run with a fixed -time sends the same bytes again, as a retrying Prometheus does.
// - The body is one Snappy block (gzip under -gzip), with the headers of a 1.0 client beside
//   those of OTEL_EXPORTER_OTLP_HEADERS and -basicauth.  OnHttpDone ends each request, as it
//   ends an http export: an export passes on a 2xx answer, and a 204's empty body rejects
//   none; report.otlptraf counts each answer's status (answer_code) and body bytes (n_answer_byte).
// - The exports count as the metrics signal: n_metric counts their series or metadata entries.

#include "include/algo.h"
#include "include/otlptraf.h"
#include "include/lib_gzip.h"
#include "include/gen/prompb_gen.h"
#include "include/gen/prompb_gen.inl.h"

// Insert label NAME=VALUE into TS, keeping the labels sorted by name, as Prometheus sends them.
static void InsertLabel(prompb::TimeSeries &ts, strptr name, strptr value) {
    i64 at = 0;
    while (at < labels_N(ts) && algo::strptr_Lt(labels_qFind(ts, at).name, name)) {
        at++;
    }
    prompb::Label &label = labels_AllocAt(ts, at);
    label.name = name;
    label.value = value;
}

// Return the msg of row KEY of x2db.otlpsynth.  A missing row stops the run.
static strptr PromSynth(strptr key) {
    otlptraf::FOtlpsynth *synth = otlptraf::ind_otlpsynth_Find(key);
    vrfy(synth, tempstr() << "otlptraf: a row of x2db.otlpsynth is missing" << Keyval("otlpsynth", key));
    return synth->msg;
}

// Fill FDb.prom_req, empty: -batch series of row prom.series of x2db.otlpsynth, the value of
// __name__ ending in _<s>, with -samples samples each and, under -attr_size, the label
// otlptraf_attr; or under -metadata -batch entries of row prom.metadata, the family name
// ending in _<s>.  A row that does not read stops the run.
static void BuildPromReq() {
    otlptraf::FDb &db = otlptraf::_db;
    prompb::WriteRequest &req = db.prom_req;
    frep_(s, i64(db.cmdline.batch)) {
        bool ok = true;
        if (db.cmdline.metadata) {
            prompb::MetricMetadata &md = metadata_Alloc(req);
            ok = prompb::MetricMetadata_ReadStrptrMaybe(md, PromSynth("prom.metadata"));
            md.metric_family_name << "_" << s;
        } else {
            prompb::TimeSeries &ts = timeseries_Alloc(req);
            ok = prompb::TimeSeries_ReadStrptrMaybe(ts, PromSynth("prom.series"));
            ind_beg(prompb::TimeSeries_labels_curs, label, ts) if (label.name == "__name__") {
                label.value << "_" << s;
            }ind_end;
            if (ch_N(db.attr) > 0) {
                InsertLabel(ts, "otlptraf_attr", db.attr);
            }
            algo::aryptr<prompb::Sample> samples = samples_AllocN(ts, i64(db.cmdline.samples));
            (void)samples;
        }
        vrfy(ok, "otlptraf: a prom row of x2db.otlpsynth does not read");
    }
}

// Return T of the synthetic samples in milliseconds since the epoch: -time, else the time of
// th_send's first tick, else (under -print) the clock.
static i64 PromBaseMs() {
    otlptraf::FDb &db = otlptraf::_db;
    i64 ret = db.cmdline.time.value;
    if (ret == 0) {
        ret = db.start_time.value != 0 ? db.start_time.value : algo::CurrUnTime().value;
    }
    return ret / 1000000;
}

// Write the next synthetic remote_write request into FDb.body as protobuf, and set EXP's
// signal (metrics), items and units (its series or metadata entries).  The first call
// builds FDb.prom_req; each call takes the next request number and stamps its samples.
static void PromBody(otlptraf::FExport &exp) {
    otlptraf::FDb &db = otlptraf::_db;
    vrfy(otlptraf::replay_N() == 0, "otlptraf: -replay sends OTLP JSON, which a prom(s):// URL does not take");
    if (timeseries_N(db.prom_req) == 0 && metadata_N(db.prom_req) == 0) {
        BuildPromReq();
    }
    i64 index = i64(db.next_id++);
    i64 base_ms = PromBaseMs();
    i64 nsample = db.cmdline.samples;
    ind_beg(prompb::WriteRequest_timeseries_curs, ts, db.prom_req) {
        i64 s = ind_curs(ts).index;
        ind_beg(prompb::TimeSeries_samples_curs, sample, ts) {
            i64 step = index * nsample + ind_curs(sample).index;
            sample.timestamp = base_ms + step * 1000;
            sample.value = double(s * 1000 + step);
        }ind_end;
    }ind_end;
    ary_RemoveAll(db.body);
    prompb::WriteRequest_PbufEncode(db.body, db.prom_req);
    exp.p_otlpsignal = otlptraf::ind_otlpsignal_Find("metrics");
    exp.n_item = db.cmdline.batch;
    exp.n_unit = db.cmdline.batch;
}

// Return the URL each request goes to: -url with prom replaced by http and proms by https,
// and /api/v1/write appended when -url names no path.
static tempstr PromUrl() {
    strptr url = otlptraf::_db.cmdline.url;
    strptr rest = algo::Pathcomp(url, ":LR");
    tempstr ret(algo::Pathcomp(url, ":LL") == "proms" ? "https:" : "http:");
    ret << rest;
    if (algo::FindChar(algo::RestFrom(rest, 2), '/') < 0) {
        ret << "/api/v1/write";
    }
    return ret;
}

// Open the promwrite framing: find the codec of the body (FDb.p_codec), snappy or under -gzip
// gzip; libcurl opens each connection with its first request, so the sending starts at once.
void otlptraf::otlpframing_promwrite_open(otlptraf::FDb &db) {
    db.p_codec = lib_gzip::ind_codec_Find(db.cmdline.gzip ? "gzip" : "snappy");
    vrfy(db.p_codec, "otlptraf: lib_gzip has no row of the codec");
    StartSending();
}

// Print the request EXP as hex of its protobuf before the codec, one line, the input of
// pbapi -decode -msg:prompb.WriteRequest.
void otlptraf::otlpframing_promwrite_print(otlptraf::FExport &exp) {
    PromBody(exp);
    tempstr hex;
    algo::memptr_PrintHex(ary_Getary(otlptraf::_db.body), hex);
    prlog(hex);
}

// Post the request EXP in one Snappy block (gzip under -gzip) with the headers of a
// remote_write 1.0 client and those PrepCall adds.
void otlptraf::otlpframing_promwrite_start(otlptraf::FExport &exp) {
    otlptraf::FDb &db = otlptraf::_db;
    PromBody(exp);
    lib_curl::FCall &call = lib_curl::call_Alloc();
    algo::memptr pb = ary_Getary(db.body);
    lib_gzip::Compress(*db.p_codec, pb, 0, call.req.body);
    call.req.method = "POST";
    call.req.url = PromUrl();
    lib_curl::headers_Alloc(call.req) = tempstr() << "Content-Encoding: " << db.p_codec->codec;
    lib_curl::headers_Alloc(call.req) = "Content-Type: application/x-protobuf";
    lib_curl::headers_Alloc(call.req) = "X-Prometheus-Remote-Write-Version: 0.1.0";
    lib_curl::headers_Alloc(call.req) = "User-Agent: otlptraf";
    otlptraf::PrepCall(call.req);
    lib_curl::done_Set2(call, exp, otlptraf::OnHttpDone);
    exp.n_byte = u32(ch_N(call.req.body));
    otlptraf::BeginSend(exp);
    lib_curl::CurlBegin(call);
}
