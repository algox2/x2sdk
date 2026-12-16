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
// Source: cpp/otlptraf/main.cpp
//
// otlptraf sends an OTLP load to one endpoint and reports how the endpoint took it.
// - An export is one batch (otlp.cpp): a synthetic ExportTraceServiceRequest,
//   ExportLogsServiceRequest or ExportMetricsServiceRequest (-signal, -batch, -spans,
//   -attr_size), or the next line of -replay, an OTLP JSON batch with new ids per pass.
// - The scheme of -url names a row of x2db.otlpscheme, whose framing (x2db.otlpframing)
//   carries each export: http.cpp posts it, kafka.cpp writes it as Kafka records in the
//   otelcol kafka exporter's layout, and prom.cpp posts a Prometheus remote_write request
//   in its place.  A framing's open hook readies the transport and
//   then calls StartSending; its start hook sends one export; FinishExport ends it.
// - th_send holds one rate (-rate exports/s) for the process: each tick starts the
//   exports the rate owes since the first tick.  An export that comes due while
//   -inflight are in flight is counted in n_defer and never sent, so the rate stays an
//   upper bound and a slow server shows as defers.  -rate:0 starts the next export as
//   soon as one ends.
// - A failed export is printed (the first few), counted, and makes the exit code nonzero.
// - Headers, such as the token, come from OTEL_EXPORTER_OTLP_HEADERS as the OpenTelemetry
//   SDKs read it (k=v pairs split on ',', values percent-decoded), so they stay off argv.
//   -basicauth names a file of <user>:<password>, sent as a Basic Authorization header,
//   so a password stays off argv too.
//   The TLS files of an http(s) or grpc(s) export come from OTEL_EXPORTER_OTLP_CERTIFICATE
//   (the CA), OTEL_EXPORTER_OTLP_CLIENT_CERTIFICATE and OTEL_EXPORTER_OTLP_CLIENT_KEY.
// cpp.facts: the outcomes are counters of report.otlptraf, since a load run makes
// millions of exports and the report needs only their totals.

#include "include/algo.h"
#include "include/otlptraf.h"
#include "include/lib_otlp.h"
#include <algorithm>

// Failures printed in full; the rest are counted only
static const u64 PrintFailMax = 10;

// Count the items of an export of each signal in its counter of report.otlptraf.
void otlptraf::otlpsignal_traces_count(otlptraf::FExport &exp) {
    otlptraf::_db.report.n_span += exp.n_item;
}

// Add the items of EXP to report.otlptraf.n_log.
void otlptraf::otlpsignal_logs_count(otlptraf::FExport &exp) {
    otlptraf::_db.report.n_log += exp.n_item;
}

// Add the items of EXP to report.otlptraf.n_metric.
void otlptraf::otlpsignal_metrics_count(otlptraf::FExport &exp) {
    otlptraf::_db.report.n_metric += exp.n_item;
}

// End the loop once no export starts and none is in flight.
static void ExitMaybe() {
    if (otlptraf::_db.stopped && otlptraf::_db.n_inflight == 0) {
        algo_lib::ReqExitMainLoop();
    }
}

// Start no more exports: -max or -dur is reached, or the transport is gone.
void otlptraf::Stop() {
    otlptraf::_db.stopped = true;
    bh_timehook_Remove(otlptraf::_db.th_send);
    ExitMaybe();
}

// Start the next export through the run's framing.  The export that reaches -max stops
// the sending before it starts, since the framing may end it at once (FinishExport).
// The framing calls BeginSend when the request goes out.
static void StartExport() {
    otlptraf::FDb &db = otlptraf::_db;
    otlptraf::FExport &exp = otlptraf::fexport_Alloc();
    db.report.n_start++;
    db.n_inflight++;
    if (db.max > 0 && db.report.n_start >= db.max) {
        otlptraf::Stop();
    }
    otlptraf::start_Call(*db.p_framing, exp);
}

// Note that the request of the export EXP goes out now, its body built: its latency
// starts here, so it leaves out the build.
void otlptraf::BeginSend(otlptraf::FExport &exp) {
    exp.begin_time = algo::CurrUnTime();
}

// Count the answer of EXP under its HTTP status in FDb.answer_code; an export with no
// HTTP answer (a transport error, Kafka) has code 0 and counts nowhere.  libcurl reads a
// status of three digits, so the array holds at most 1000 elements.
static void CountAnswerCode(otlptraf::FExport &exp) {
    if (exp.code > 0) {
        while (otlptraf::answer_code_N() <= i32(exp.code)) {
            otlptraf::answer_code_Alloc() = 0;
        }
        otlptraf::answer_code_qFind(exp.code)++;
    }
}

// Write the counts of FDb.answer_code into report.otlptraf.answer_code as code=count
// pairs split on ',', in ascending code.
static void PrintAnswerCode(cstring &out) {
    algo::ListSep sep(",");
    ind_beg(otlptraf::_db_answer_code_curs, count, otlptraf::_db) {
        if (count > 0) {
            out << sep << ind_curs(count).index << "=" << count;
        }
    }ind_end;
}

// End the export EXP: time it when REACHED (its server answered), count its answer's
// status and, when it passes, its answer bytes; count it as passed when FAIL is empty and
// REJECTED is 0, else print FAIL (the first few) and count it as failed; free it.  The
// framing's done hook sets EXP's code and n_answer_byte.  Under -rate:0 th_send runs
// again at once and starts the next export.
void otlptraf::FinishExport(otlptraf::FExport &exp, bool reached, i64 rejected, strptr fail) {
    otlptraf::FDb &db = otlptraf::_db;
    if (reached) {
        otlptraf::latency_Alloc() = u64(i64_Max((algo::CurrUnTime() - exp.begin_time).value / 1000, 0));
    }
    db.n_inflight--;
    CountAnswerCode(exp);
    if (elems_N(fail) == 0 && rejected == 0) {
        db.report.n_ok++;
        otlptraf::count_Call(*exp.p_otlpsignal, exp);
        db.report.n_unit += exp.n_unit;
        db.report.n_byte += exp.n_byte;
        db.report.n_answer_byte += exp.n_answer_byte;
        db.report.n_record += exp.n_record;
    } else {
        db.report.n_fail++;
        db.report.n_reject += rejected;
        if (db.report.n_fail <= PrintFailMax) {
            // a Keyval that opens a string writes no separator, so FAIL may start with its key
            prerr("otlptraf.fail  " << algo::Trimmed(fail)
                  << Keyval("comment", db.report.n_fail == PrintFailMax ? "later failures are counted only" : ""));
        }
    }
    otlptraf::fexport_Delete(exp);
    // cpp.step: the next export starts from th_send, never inside the framing that ends this one
    if (db.rate == 0 && !db.stopped) {
        algo_lib::ThScheduleIn(db.th_send, algo::SchedTime());
    }
    ExitMaybe();
}

// Step th_send: start the exports the rate owes since the first tick (export i comes due
// at i/rate seconds, so N exports take N/rate), deferring each
// that finds -inflight in flight; under -rate:0, fill the slots free when the step
// begins, since an export the framing ends at once frees its slot again (FinishExport
// then schedules the next step).  Past -dur, stop.
// cpp.steplist: a due export that finds no slot is a measured outcome (n_defer); a
// retry would hide that the rate was not held.
static void SendStep() {
    otlptraf::FDb &db = otlptraf::_db;
    algo::UnTime now = algo::CurrUnTime();
    if (db.start_time.value == 0) {
        db.start_time = now;
    }
    double elapsed = algo::ToSecs(now - db.start_time);
    bool ended = db.cmdline.dur > 0 && elapsed >= db.cmdline.dur;
    // the exports due by -dur, the last one at -dur itself, start before the run stops; the
    // product gets a nanosecond of slack, so 2.3 s at 100/s, 229.99999999999997, owes 230
    double owed = (ended ? db.cmdline.dur : elapsed) * db.rate;
    u64 due = db.rate > 0 ? u64(owed + db.rate * 1e-9) : 0;
    while (!db.stopped && db.rate > 0 && db.n_due < due) {
        db.n_due++;
        if (db.n_inflight < db.cmdline.inflight) {
            StartExport();
        } else {
            db.report.n_defer++;
        }
    }
    u32 n_free = db.rate == 0 && !ended && db.n_inflight < db.cmdline.inflight ? db.cmdline.inflight - db.n_inflight : 0;
    for (u32 i = 0; i < n_free && !db.stopped; i++) {
        StartExport();
    }
    if (ended) {
        otlptraf::Stop();
    }
}

// Start th_send, once the framing's transport is ready; the first tick sets the run's
// start time.
void otlptraf::StartSending() {
    otlptraf::FDb &db = otlptraf::_db;
    hook_Set0(db.th_send, SendStep);
    // a tick at most every 0.1 s, so a slow rate still sees -dur end on time
    algo_lib::ThScheduleRecur(db.th_send, algo::ToSchedTime(db.rate > 0 ? double_Max(double_Min(1 / db.rate, 0.1), 0.001) : 0.001));
}

// Step th_progress: print the exports of the last second.
static void ProgressStep() {
    otlptraf::FDb &db = otlptraf::_db;
    verblog("otlptraf.progress" << Keyval("ok_sec", db.report.n_ok - db.prev_ok) << Keyval("n_ok", db.report.n_ok) << Keyval("n_fail", db.report.n_fail)
            << Keyval("n_defer", db.report.n_defer) << Keyval("n_inflight", db.n_inflight));
    db.prev_ok = db.report.n_ok;
}

// Return the NUM/DEN nearest-rank percentile of the answered exports' latencies, sorted, in
// milliseconds.
static double LatencyMs(i64 num, i64 den) {
    return double(algo::Percentile(otlptraf::latency_Getary(), num, den)) / 1000;
}

// Return the Authorization header line of the Basic credential in FILE, one line
// <user>:<password>.  A file that holds no such line stops the run, naming the file and
// never its text.
static tempstr BasicAuthHeader(algo::strptr file) {
    tempstr line(algo::Trimmed(algo::FileToString(file, algo::FileFlags())));
    vrfy(algo::FindChar(line, ':') > 0 && algo::FindChar(line, '\n') < 0, tempstr() << "otlptraf.basicauth" << Keyval("file", file)
         << Keyval("comment", "give -basicauth a file of one line <user>:<password>"));
    tempstr ret("Authorization: Basic ");
    algo::strptr_PrintBase64(line, ret);
    return ret;
}

// Keep the header lines OTEL_EXPORTER_OTLP_HEADERS asks for (lib_otlp::ExportHeaders)
// and the one -basicauth makes, and the TLS files the OTEL_EXPORTER_OTLP certificate
// variables name.
static void LoadHeaders() {
    otlptraf::FDb &db = otlptraf::_db;
    tempstr headers(lib_otlp::ExportHeaders());
    ind_beg(algo::Line_curs, line, headers) {
        ary_Alloc(otlptraf::_db.headers) = line;
    }ind_end;
    // one credential a request: two Authorization headers would leave the server to pick
    if (db.cmdline.basicauth != "") {
        vrfy(otlptraf::GetHeader("Authorization") == "", tempstr() << "otlptraf.basicauth_twice"
             << Keyval("comment", "OTEL_EXPORTER_OTLP_HEADERS holds an Authorization already; drop it or -basicauth"));
        ary_Alloc(otlptraf::_db.headers) = BasicAuthHeader(db.cmdline.basicauth);
    }
    const char *ca = getenv(algo_lib::dev_envvar_OTEL_EXPORTER_OTLP_CERTIFICATE);
    const char *cert = getenv(algo_lib::dev_envvar_OTEL_EXPORTER_OTLP_CLIENT_CERTIFICATE);
    const char *key = getenv(algo_lib::dev_envvar_OTEL_EXPORTER_OTLP_CLIENT_KEY);
    db.cafile = ca ? ca : "";
    db.certfile = cert ? cert : "";
    db.keyfile = key ? key : "";
}

// Give REQ, an export's call over http(s) or grpc(s), what every such call carries: the
// header lines LoadHeaders kept, the TLS files, and the timeouts.
void otlptraf::PrepCall(lib_curl::FRequest &req) {
    otlptraf::FDb &db = otlptraf::_db;
    ind_beg(algo::StringAry_ary_curs,header,db.headers) {
        lib_curl::headers_Alloc(req) = header;
    }ind_end;
    req.cafile = db.cafile;
    req.certfile = db.certfile;
    req.keyfile = db.keyfile;
    req.connect_timeout_sec = 10;
    req.total_timeout_sec = db.cmdline.timeout;
}

// Return the value of header NAME of the lines LoadHeaders kept, matched without case,
// as the Collector's client metadata holds the headers of a request; empty when absent.
tempstr otlptraf::GetHeader(strptr name) {
    tempstr ret;
    ind_beg(algo::StringAry_ary_curs,header,otlptraf::_db.headers) {
        if (ch_N(ret) == 0 && algo::StrEqual(algo::Pathcomp(header, ":LL"), name, false)) {
            ret = algo::Trimmed(algo::Pathcomp(header, ":LR"));
        }
    }ind_end;
    return ret;
}

// Print -max exports (one when it is 0) through the framing's print hook, and send nothing.
static void PrintExports() {
    otlptraf::FDb &db = otlptraf::_db;
    frep_(i, db.max > 0 ? db.max : 1) {
        otlptraf::FExport &exp = otlptraf::fexport_Alloc();
        otlptraf::print_Call(*db.p_framing, exp);
        otlptraf::fexport_Delete(exp);
    }
}

// Send the load: open the framing, which starts th_send; run until -max or -dur, wait
// for the exports in flight, and print report.otlptraf.  A failed export, a run with
// none passed, or a lost broker connection (CloseConn) sets a nonzero exit code.
static void SendLoad() {
    otlptraf::FDb &db = otlptraf::_db;
    command::otlptraf &cmd = db.cmdline;
    vrfy(db.max > 0 || cmd.dur > 0, "otlptraf: -max or -dur bounds the run");
    otlptraf::open_Call(*db.p_framing, db);
    hook_Set0(db.th_progress, ProgressStep);
    algo_lib::ThScheduleRecur(db.th_progress, algo::ToSchedTime(1.0));
    otlptraf::MainLoop();
    bh_timehook_Remove(db.th_progress);
    std::sort(db.latency_elems, db.latency_elems + otlptraf::latency_N());
    double dur = db.start_time.value != 0 ? algo::ToSecs(algo::CurrUnTime() - db.start_time) : 0;
    report::otlptraf &report = db.report;
    report.url = cmd.url;
    report.dur_sec = dur;
    report.ok_sec = dur > 0 ? report.n_ok / dur : 0;
    report.span_sec = dur > 0 ? report.n_span / dur : 0;
    report.lat_p50_ms = LatencyMs(50, 100);
    report.lat_p99_ms = LatencyMs(99, 100);
    report.lat_max_ms = LatencyMs(1, 1);
    PrintAnswerCode(report.answer_code);
    prlog(report);
    if (db.report.n_defer > 0) {
        prerr("otlptraf.defer" << Keyval("n_defer", db.report.n_defer)
              << Keyval("comment", "exports came due while -inflight were in flight and were not sent; raise -inflight or lower -rate"));
    }
    // a lost broker connection (CloseConn) has set the exit code already
    algo_lib::_db.exit_code = algo_lib::_db.exit_code != 0 || db.report.n_fail > 0 || db.report.n_ok == 0;
}

void otlptraf::Main() {
    otlptraf::FDb &db = otlptraf::_db;
    command::otlptraf &cmd = db.cmdline;
    db.rate = algo::ParseSizeD(cmd.rate, -1);
    vrfy(db.rate > 0 || cmd.rate == "0", tempstr() << "otlptraf: -rate is not a readable rate" << Keyval("rate", cmd.rate));
    db.max = algo::ParseSize(cmd.max);
    vrfy(db.max > 0 || cmd.max == "0", tempstr() << "otlptraf: -max is not a readable count" << Keyval("max", cmd.max));
    vrfy(cmd.batch > 0 && cmd.spans > 0 && cmd.inflight > 0, "otlptraf: -batch, -spans and -inflight are at least 1");
    while (algo::EndsWithQ(cmd.url, "/")) {
        cmd.url.ch_n--;
    }
    // -print with no -url prints the http framing's exports
    tempstr scheme(cmd.url == "" ? strptr("http") : algo::Pathcomp(cmd.url, ":LL"));
    otlptraf::FOtlpscheme *p_scheme = otlptraf::ind_otlpscheme_Find(scheme);
    vrfy(p_scheme && (cmd.url != "" || cmd.print), tempstr() << "otlptraf: -url names no scheme of x2db.otlpscheme"
         << Keyval("url", cmd.url) << Keyval("comment", "give -url as http(s)://host:port, grpc(s)://host:port or kafka://host:port"));
    db.p_framing = otlptraf::ind_otlpframing_Find(p_scheme->otlpframing);
    u64 attr_size = algo::ParseSize(cmd.attr_size);
    frep_(i, attr_size) {
        db.attr << char('a' + i % 26);
    }
    // mix the clock before the pid: an unmixed XOR repeats for producers started together
    db.salt = Mix(cmd.seed != 0 ? cmd.seed : Mix(algo::CurrUnTime().value) ^ u64(getpid()));
    db.rng = db.salt;
    ind_beg(otlptraf::_db_otlpsignal_curs, signal, db) {
        signal.p_lib = lib_otlp::ind_otlpsignal_Find(signal.otlpsignal);
        vrfy(signal.p_lib, tempstr() << "otlptraf: lib_otlp has no row of the signal" << Keyval("signal", signal.otlpsignal));
    }ind_end;
    db.p_signal = otlptraf::ind_otlpsignal_Find(cmd.signal);
    vrfy(db.p_signal, tempstr() << "otlptraf: -signal names no row of x2db.otlpsignal" << Keyval("signal", cmd.signal));
    if (cmd.replay != "") {
        LoadReplay();
    }
    LoadHeaders();
    if (cmd.print) {
        PrintExports();
    } else {
        SendLoad();
    }
}
