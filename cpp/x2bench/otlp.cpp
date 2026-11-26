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
// Target: x2bench (exe) -- X2 pub/sub benchmark tool
// Exceptions: yes
// Source: cpp/x2bench/otlp.cpp
//
// The OTLP facade: an otlp run's producers export spans with telemetrygen, the
// OpenTelemetry load generator, to x2gw's OTLP route POST /v1/traces on the http
// ports (dev.netprotocarrier), and the route appends each export to the stream the
// x2db.otlpsink row of the token's principal names.  One message is one trace of
// OtlpTraceSpans spans: telemetrygen v0.140 makes a root span lets-go and a child
// okey-dokey-0 at --child-spans 0.
// - The orchestrator makes one bench principal per stream before the workers begin
//   (OtlpProvision): the user, a write grant on the stream, the sink row, and a write
//   token that expires; the open directive hands each writer its stream's token
//   (otoken, right after its ostream).
// - The worker spawns one telemetrygen per traf per batch (OtlpSpawnTraf), with the
//   token in the child's environment alone, never on argv, as one trace per message,
//   and credits the traces its log reports when it exits
//   (OtlpCreditTraf).  A failed export is a reject.
// - telemetrygen reports no answer per export and no byte count, so a batch reports
//   traces and their rate; its bytes read 0.
// - A steady rate paces each traf with telemetrygen's rate limiter (--rate); every
//   other shape is refused, as for nats.
// - With -lfch, the orchestrator times each span's landing in Langfuse, where a relay
//   (x2otlp) reading the test's streams posts it (LfStart, lfcount_Step, LfMarkEnd).

#include "include/algo.h"
#include "include/x2bench.h"
#include "include/lib_otlp.h"
#include "include/lib_x2cli.h"
#include "include/lib_curl.h"
#include "include/lib_cred.h"
#include <algorithm>

// TRUE when this process runs an otlp run: -netproto:otlp, which the orchestrator
// passes down on each worker's command line.
bool x2bench::OtlpNetprotoQ() {
    return x2bench::_db.cmdline.netproto == dev_Netproto_netproto_otlp;
}

// Return the bench principal of the stream PATH: otb and 16 hex digits of two 32-bit
// hashes of the path with different seeds, a name X2 takes as a user (letters and
// digits), the same on every run, so a second run finds its principal made.
static tempstr OtlpUserOfPath(algo::strptr path) {
    tempstr ret("otb");
    u64 h = u64(algo::cstring_Hash(0, path)) | (u64(algo::cstring_Hash(0x9e3779b9, path)) << 32);
    frep_(i, 16) {
        ret << "0123456789abcdef"[(h >> (4 * i)) & 15];
    }
    return ret;
}

// Make, for each stream of the test, the bench principal the OTLP route writes it as:
// the user (a second run finds it made, and its refusal is ignored), a write grant on
// the stream that leaves it open to the bench's readers (lib_otlp::AddSinkAcl), the
// x2db.otlpsink row (lib_otlp::GetSinkRow), written to /sys/req with x2write, and a
// write token that expires in a day, which the open directive hands the writers.  A
// principal takes one token per run (FDb.otlptoken), which OtlpRevoke revokes as the run
// ends, however the loop ends; only a run that a signal kills leaves its tokens to expire.  The first token user -create
// mints is revoked at once.  The users, grants and sink rows stay for the next run, since a
// principal's name derives from its stream's path.  A refused grant, or a stream with no token, stops the run, naming the stream,
// since its writers could not sign their exports.  Synthetic /dev/ streams have no sink
// and are skipped.
void x2bench::OtlpProvision() {
    cstring rows;
    ind_beg(x2bench::_db_cd_stream_curs, stream, x2bench::_db) {
        if (!algo::StartsWithQ(stream.name, "/dev/")) {
            stream.otlp_user = OtlpUserOfPath(stream.name);
            cstring said;
            // a user an earlier run made is refused as "principal already exists"; any other refusal stops
            // the run.  A user made now comes with a first token, which nothing uses: revoke it
            int made = x2bench::X2cliRun(tempstr() << "user " << algo::strptr_ToSsimWord(stream.otlp_user) << " -create", &said, true);
            vrfy(made == 0 || algo::FindStr(said, "principal already exists") >= 0, tempstr() << "x2bench: the otlp bench user was refused"
                 << Keyval("user", stream.otlp_user) << Keyval("status", algo::DescribeWaitStatus(made)));
            tempstr first(made == 0 ? lib_otlp::FindToken(said) : tempstr());
            if (first != "") {
                cstring gone;
                int revoked = x2bench::X2cliRun(lib_otlp::GetRevokeCmd(first), &gone, true);
                vrfy(revoked == 0, tempstr() << "x2bench: the first token of a new otlp bench user was not revoked"
                     << Keyval("user", stream.otlp_user) << Keyval("status", algo::DescribeWaitStatus(revoked)));
            }
            cstring grant;
            lib_otlp::AddSinkAcl(stream.otlp_user, stream.name, "w", false, grant);
            int status = x2bench::X2cliRun(grant, &said, true);
            vrfy(status == 0, tempstr() << "x2bench: the otlp write grant was refused" << Keyval("stream", stream.name)
                 << Keyval("user", stream.otlp_user) << Keyval("status", algo::DescribeWaitStatus(status)));
            rows << lib_otlp::GetSinkRow(stream.otlp_user, stream.name) << "\n";
        }
    }ind_end;
    if (ch_N(rows) > 0) {
        tempstr path = tempstr() << "temp/x2bench/otlpsink." << getpid() << ".ssim";
        algo::StringToFile(rows, path);
        command::x2write x2write;
        x2write.gw = x2bench::_db.cmdline.gw;
        x2write.tlsconf = x2bench::_db.cmdline.tlsconf;
        x2write.env = x2bench::_db.cmdline.env;
        x2write.r = true;
        x2write.stream = "/sys/req";
        x2write.payload = command_x2write_payload_ssim;
        command::bash_proc bash;
        bash.cmd.c << command::x2write_ToCmdline(x2write) << " < " << algo::strptr_ToBash(path);
        int status = lib_x2cli::ChildRun(bash);
        vrfy(status == 0, tempstr() << "x2bench: the otlp sink rows were refused"
             << Keyval("file", path) << Keyval("status", algo::DescribeWaitStatus(status)));
        algo::DeleteFile(path);
    }
    ind_beg(x2bench::_db_cd_stream_curs, stream, x2bench::_db) {
        if (stream.otlp_user != "") {
            cstring said;
            int status = 0;
            x2bench::FOtlptoken *token = x2bench::ind_otlptoken_Find(stream.otlp_user);
            if (!token) {
                status = x2bench::X2cliRun(tempstr() << "token -create -user:" << algo::strptr_ToSsimWord(stream.otlp_user)
                                           << " -perm:w -ttl:86400", &said, true);
                tempstr found(lib_otlp::FindToken(said));
                if (found != "") {
                    token = &x2bench::otlptoken_Alloc();
                    token->user = stream.otlp_user;
                    token->token = found;
                    vrfy_(x2bench::otlptoken_XrefMaybe(*token));
                }
            }
            vrfy(status == 0 && token, tempstr() << "x2bench: no otlp token for the stream"
                 << Keyval("stream", stream.name) << Keyval("user", stream.otlp_user)
                 << Keyval("status", algo::DescribeWaitStatus(status)));
        }
    }ind_end;
    verblog("x2bench.otlp_provision" << Keyval("nstream", x2bench::cd_stream_N()));
}

// Revoke each write token this run made for its otlp bench principals (FDb.otlptoken),
// as the orchestrator's run ends; a refusal is reported, and the token expires within a day.
void x2bench::OtlpRevoke() {
    ind_beg(x2bench::_db_otlptoken_curs, token, x2bench::_db) {
        cstring said;
        int status = x2bench::X2cliRun(lib_otlp::GetRevokeCmd(token.token), &said, true);
        if (status != 0) {
            prerr("x2bench.otlp_revoke" << Keyval("user", token.user) << Keyval("status", algo::DescribeWaitStatus(status))
                  << Keyval("comment", "a bench token was not revoked; it expires within a day"));
        }
    }ind_end;
    x2bench::otlptoken_RemoveAll();
}

// Find the telemetrygen client of this worker: the release's own (usr/bin/telemetrygen,
// as x2rel stages an x2w package) when there is one, else the one on PATH.  A worker
// with neither stops, saying where the client comes from.
void x2bench::OtlpInit() {
    vrfy(x2bench::_db.cmdline.datagw != "",
         "x2bench: a worker on a facade netproto is given its data endpoint as -datagw");
    ch_RemoveAll(x2bench::_db.telemetrygen);
    if (algo::FileQ("usr/bin/telemetrygen")) {
        x2bench::_db.telemetrygen << "usr/bin/telemetrygen";
    } else {
        command::bash_proc bash;
        bash.cmd.c << "command -v telemetrygen >/dev/null";
        vrfy(lib_x2cli::ChildRun(bash) == 0,
             "x2bench: no telemetrygen here; install it (go install github.com/open-telemetry/opentelemetry-collector-contrib/cmd/telemetrygen@v0.140.0) or stage it in the release");
        x2bench::_db.telemetrygen << "telemetrygen";
    }
    verblog(x2bench::_db.cmdline.wname << " x2bench.telemetrygen" << Keyval("telemetrygen", x2bench::_db.telemetrygen));
}

// Return TOKEN's Authorization header as OTEL_EXPORTER_OTLP_TRACES_HEADERS takes it:
// its reader splits on ',' and the first '=', and decodes the value with Go's
// url.PathUnescape, so every other byte is percent-encoded.
static tempstr OtlpHeaderEnv(algo::strptr token) {
    tempstr ret("Authorization=Bearer%20");
    frep_(i, elems_N(token)) {
        u8 c = token[i];
        if (algo_lib::IdentCharQ(c) || c == '+' || c == '/' || c == '=' || c == '.' || c == '-') {
            ret << char(c);
        } else {
            ret << '%' << "0123456789ABCDEF"[c >> 4] << "0123456789ABCDEF"[c & 15];
        }
    }
    return ret;
}

// Start TRAF's next telemetrygen run for the open batch and leave it running, as a nats
// client runs (cd_traf_reap reaps it, and starts the next run while spans remain).  A run
// exports at most OtlpRunTraces traces, at the traf's pace (unthrottled when it has
// none), to this worker's
// data gateway at /v1/traces, signed with the traf's token, which reaches the child in its
// environment alone.  The batch processor holds every span of the run, so an unthrottled
// run drops none, and the bound keeps that queue to a few hundred MB per process: a queue
// of a whole batch (millions of spans) ran a load host out of memory.  The batch's time
// starts at its first run.  Stdout and stderr go to the traf's log (OtlpCreditTraf).
// telemetrygen v0.140 fixes the batch timeout at 1 s (WithBatchTimeout over
// OTEL_BSP_SCHEDULE_DELAY), so a span waits up to 1 s on the client below a full export.
// Each post carries OtlpExportSpans spans, so it fits the gateway's message allowance
// (topo maxpayload less a header reserve, 64 KB by default): a telemetrygen span is
// about 150 bytes of protobuf, so a post is about 38 KB; a post of 512 (77 KB) took
// a 413 on a cluster of the default allowance.
// Spans of one telemetrygen trace
static const u64 OtlpTraceSpans = 2;
// Traces of one telemetrygen run at most; a larger batch takes several runs in turn
static const u64 OtlpRunTraces = 125000;
// Spans of one post
static const u64 OtlpExportSpans = 256;

void x2bench::OtlpSpawnTraf(x2bench::FTraf &traf) {
    vrfy(!x2bench::cd_traf_reap_InLlistQ(traf), tempstr()
         << "x2bench: a telemetrygen for this traf is already running" << Keyval("traf", traf.traf));
    vrfy(traf.otlp_token != "", tempstr() << "x2bench: the open directive gave this traf no otlp token"
         << Keyval("traf", traf.traf));
    x2bench::FBatch *batch = x2bench::zd_batch_First();
    ch_RemoveAll(traf.csv);
    traf.csv << algo::DirFileJoin(algo_lib::GetTempDir(), tempstr() << x2bench::_db.cmdline.wname << "-"
                                  << algo::Pathcomp(traf.traf, "/RR") << "-otlp-" << (batch ? batch->batch_no : 0) << ".log");
    (void)algo::DeleteFile(traf.csv);
    algo_lib::FProc &proc = traf.proc;
    ary_RemoveAll(proc.args);
    ary_Alloc(proc.args) = x2bench::_db.telemetrygen;
    ary_Alloc(proc.args) = "traces";
    ary_Alloc(proc.args) = "--otlp-http";
    ary_Alloc(proc.args) = "--otlp-insecure";
    ary_Alloc(proc.args) = "--otlp-endpoint";
    ary_Alloc(proc.args) = x2bench::_db.cmdline.datagw;
    ary_Alloc(proc.args) = "--otlp-http-url-path";
    ary_Alloc(proc.args) = "/v1/traces";
    ary_Alloc(proc.args) = "--workers";
    ary_Alloc(proc.args) = "1";
    // a paced traf's rate; telemetrygen's limiter counts spans, so the rate in traces
    // goes times the spans of a trace; 0 runs unthrottled
    double span_rate = traf.pace.rate * double(OtlpTraceSpans);
    ary_Alloc(proc.args) = "--rate";
    ary_Alloc(proc.args) = tempstr() << (traf.pace.rate > 0 ? u64_Max(u64(span_rate + 0.5), 1) : 0);
    ary_Alloc(proc.args) = "--traces";
    u64 ntrace = u64_Min(traf.max_msgs - traf.otlp_sent, OtlpRunTraces);
    ary_Alloc(proc.args) = tempstr() << ntrace;
    ary_Alloc(proc.args) = "--child-spans";
    ary_Alloc(proc.args) = "0";
    ary_Alloc(proc.args) = "--service";
    ary_Alloc(proc.args) = "x2bench";
    proc.fstdin = "</dev/null";
    proc.fstdout = tempstr() << ">" << traf.csv;
    proc.fstderr = ">&1";
    proc.pgroup = true;
    tempstr header(OtlpHeaderEnv(traf.otlp_token));
    tempstr queue(tempstr() << ntrace * OtlpTraceSpans + 1);
    setenv(algo_lib::dev_envvar_OTEL_EXPORTER_OTLP_TRACES_HEADERS, Zeroterm(header), 1);
    setenv(algo_lib::dev_envvar_OTEL_BSP_MAX_EXPORT_BATCH_SIZE, Zeroterm(tempstr() << OtlpExportSpans), 1);
    setenv(algo_lib::dev_envvar_OTEL_BSP_MAX_QUEUE_SIZE, Zeroterm(queue), 1);
    if (traf.otlp_sent == 0) {
        traf.spawn_time = algo::CurrUnTime();
    }
    traf.otlp_sent += ntrace;
    algo_lib::ProcStart(proc); // ignore:x2cli_child the client runs beside the loop
    unsetenv(algo_lib::dev_envvar_OTEL_EXPORTER_OTLP_TRACES_HEADERS);
    vrfy(proc.pid > 0, tempstr() << "x2bench: telemetrygen did not start" << Keyval("traf", traf.traf));
    x2bench::cd_traf_reap_Insert(traf);
}

// Count a refused export of TRAF's telemetrygen, as a reject of the batch under the
// reason its words match (a 401 or 403 is Unauthorized, a 413 Message_too_large), and
// log TEXT, its words, beside it.
static void OtlpReject(algo::strptr text) {
    x2::Reason reason(x2_Reason_Unsupported_operation);
    if (algo::FindStr(text, "413") >= 0) {
        reason = x2::Reason(x2_Reason_Message_too_large);
    } else if (algo::FindStr(text, "401") >= 0 || algo::FindStr(text, "403") >= 0) {
        reason = x2::Reason(x2_Reason_Unauthorized);
    }
    prerr("x2bench.otlp_err" << Keyval("text", text) << Keyval("reason", reason));
    if (x2bench::FBatch *batch = x2bench::zd_batch_First()) {
        batch->n_reject++;
        x2bench::FoldReason(batch->reason, reason);
    }
}

// Credit TRAF with the traces its telemetrygen run made: the traces of each "traces
// generated" line of its log.  Each "traces export:" line is a refused
// or failed export, and a nonzero exit is a reject with the log's last line.  The
// batch's time runs from its first run's spawn to now.  Return TRUE when the batch has
// traces left for another run and this one refused none.
bool x2bench::OtlpCreditTraf(x2bench::FTraf &traf) {
    int code = algo_lib::ProcExitCode(traf.proc);
    u64 n_msg = 0;
    tempstr last;
    bool refused_line = false;
    ind_beg(algo::FileLine_curs, line, traf.csv) {
        if (algo::FindStr(line, "traces generated") >= 0) {
            n_msg += algo::ParseU64(algo::Trimmed(algo::Pathcomp(line, ":RR|}LL")), 0); // {"worker": 0, "traces": 21}
        } else if (algo::FindStr(line, "traces export:") >= 0) {
            OtlpReject(line);
            refused_line = true;
        }
        if (ch_N(line) > 0) {
            last = line;
        }
    }ind_end;
    bool refused = code != 0;
    if (refused) {
        OtlpReject(tempstr() << "telemetrygen " << algo::DescribeWaitStatus(traf.proc.status) << ": " << last);
    }
    traf.tot_msgs += n_msg;
    traf.dur_sec = double(algo::CurrUnTime().value - traf.spawn_time.value) / 1e9;
    verblog(x2bench::_db.cmdline.wname << " x2bench.otlp_run" << Keyval("traf", traf.traf)
            << Keyval("traces", n_msg) << Keyval("dur_sec", traf.dur_sec));
    (void)algo::DeleteFile(traf.csv);
    return !refused && !refused_line && traf.otlp_sent < traf.max_msgs;
}

// -----------------------------------------------------------------------------
// Fill CALL with the ClickHouse query QUERY.
static void LfSetQuery(lib_curl::FCall &call, algo::strptr query) {
    call.req.method = "POST";
    call.req.url = x2bench::_db.cmdline.lfch;
    lib_curl::headers_Alloc(call.req) = x2bench::_db.lfchauth;
    call.req.body = query;
    call.req.connect_timeout_sec = 10;
    call.req.total_timeout_sec = 120;
}

// Return the condition that selects the test's spans: its users, and a start time no
// earlier than 5 seconds before the count started, which allows for the clocks of the
// load hosts and leaves out the spans of a test that ended before.
static tempstr LfCond() {
    return tempstr() << "user_id IN (" << x2bench::_db.lfusers << ")"
                     << " AND start_time >= fromUnixTimestamp64Milli(toInt64(" << (x2bench::_db.lfstart.value / 1000000 - 5000) << "))";
}

// Return the value at quantile Q of the sorted array ARY, by nearest rank; 0 when empty.
static double LfQuantile(algo::aryptr<double> ary, double q) {
    i64 n = elems_N(ary);
    i64 rank = i64(ceil(q * double(n)));
    return n ? ary[i64_Max(0, i64_Min(n, rank) - 1)] : 0;
}

// Take the spans of each 10 ms bucket from the answer of CALL, one "bucket<TAB>count"
// line each, and record the landing of each span a bucket gained.  A failed count
// leaves the last one and is reported.  A count that began in the test before (lfstale)
// counts nothing, since its buckets and its start belong to that test.  The first count
// of a test takes the spans of each bucket before the test's start as its base (nbase):
// the test before waited until its spans landed, so those are its spans, and the test's
// own spans start only after its clients do, about a second after its start.
static void LfCountDone(x2bench::FDb &db, lib_curl::FCall &call) {
    if (db.lfstale) {
        db.lfstale = false;
    } else if (call.err == "" && call.resp.code == 200) {
        double now_ms = double(algo::CurrUnTime().value) / 1e6;
        i64 start_key = i64(db.lfstart.value / 10000000);
        u64 landed = 0;
        ind_beg(algo::Line_curs, line, call.resp.body) {
            if (algo::Trimmed(line) != "") {
                i64 key = algo::ParseI64(algo::Pathcomp(line, "\tLL"), 0);
                u64 nspan = algo::ParseU64(algo::Pathcomp(line, "\tLR"), 0);
                x2bench::FLfbucket &bucket = x2bench::ind_lfbucket_GetOrCreate(key);
                if (!db.lfbased && key < start_key) {
                    bucket.nbase = nspan;
                    bucket.nspan = nspan;
                }
                for (u64 i = bucket.nspan; i < nspan; i++) {
                    x2bench::lflandlat_Alloc() = now_ms - (double(key) * 10 + 5);
                }
                bucket.nspan = u64_Max(bucket.nspan, nspan);
                landed += bucket.nspan - bucket.nbase;
            }
        }ind_end;
        db.lfbased = true;
        db.lflanded = landed;
    } else {
        prerr("x2bench.lfcount" << Keyval("url", db.cmdline.lfch) << Keyval("code", call.resp.code) << Keyval("err", call.err)
              << Keyval("answer", algo::FirstN(ch_Getary(call.resp.body), 300))
              << Keyval("comment", "ClickHouse refused the landing count; the next count asks again"));
    }
    db.lfinflight = false;
    lib_curl::call_Delete(call);
}

// The landing count.  x2otlp posts each span of a stream under the user id that is the
// stream's last component, with the start time telemetrygen gave it.  Every 250 ms the
// orchestrator asks Langfuse's ClickHouse how many distinct spans of the test's users
// each 10 ms bucket of start time holds (events_full keeps a resent span twice until a
// merge, so the count is uniqExact of span_id).  The spans a bucket gains since the last
// count landed at this count, measured from the bucket's middle.  After the last batch
// the next test waits until every sent span landed, or -lfdrain seconds.
//
// Start the landing count of the test that starts now, when -lfch names a ClickHouse
// and the run is an otlp one: the users are the last components of the test's
// streams.  The password is read from -lfchfile once per run.
void x2bench::LfStart() {
    x2bench::FDb &db = x2bench::_db;
    if (db.cmdline.lfch != "" && OtlpNetprotoQ()) {
        if (db.lfchauth == "") {
            tempstr text(algo::FileToString(db.cmdline.lfchfile, algo::FileFlags()));
            tempstr pass(lib_cred::EvalVar(text, "LF_CH_PASS"));
            vrfy(pass != "", tempstr() << "x2bench.lfchfile" << Keyval("file", db.cmdline.lfchfile)
                 << Keyval("comment", "give -lfchfile, a file that sets LF_CH_PASS, the password of ClickHouse's user default"));
            tempstr pair(tempstr() << "default:" << pass);
            db.lfchauth << "Authorization: Basic ";
            algo::strptr_PrintBase64(pair, db.lfchauth);
        }
        db.lfusers = "";
        ind_beg(x2bench::_db_cd_stream_curs, stream, db) {
            algo::strptr user(algo::Pathcomp(stream.name, "/RR"));
            bool ok = elems_N(user) > 0;
            frep_(i, elems_N(user)) {
                ok = ok && (algo_lib::IdentCharQ(user[i]) || user[i] == '-');
            }
            if (ok && !algo::StartsWithQ(stream.name, "/dev/")) {
                db.lfusers << (db.lfusers != "" ? "," : "") << "'" << user << "'"; // ignore:hand_quote
            }
        }ind_end;
        vrfy(db.lfusers != "", "x2bench.lfusers  comment:\"the test has no stream whose last component a relay posts as a user\"");
        x2bench::lfbucket_RemoveAll();
        x2bench::lflandlat_RemoveAll();
        db.lflanded = 0;
        db.lfstale = db.lfinflight;
        db.lfbased = false;
        db.lfstart = algo::CurrUnTime();
        db.lfend = algo::UnTime();
        db.lfcount = true;
    }
}

// Ask ClickHouse how many spans of the test each bucket holds, unless a count is in
// flight; its answer lands spans (LfCountDone).  Once the last batch ended, end the
// wait when every sent span landed or -lfdrain passed, and finish the test.
void x2bench::lfcount_Step() {
    x2bench::FDb &db = x2bench::_db;
    if (!db.lfinflight) {
        lib_curl::FCall &call = lib_curl::call_Alloc();
        LfSetQuery(call, tempstr() << "SELECT intDiv(toUnixTimestamp64Milli(start_time), 10) AS b, uniqExact(span_id)"
                   << " FROM events_full WHERE " << LfCond() << " GROUP BY b FORMAT TSV");
        lib_curl::done_Set2(call, db, LfCountDone);
        db.lfinflight = true;
        lib_curl::CurlBegin(call);
    }
    if (db.lfend != algo::UnTime() && LfFinishMaybe()) {
        db.lfcount = false;
        x2bench::NextTest();
    }
}

// End the test's landing wait when it is over: every sent span landed, or -lfdrain seconds
// passed since the last batch.  Print the landing report then, set the exit code when spans
// were lost, and return true; else return false.
bool x2bench::LfFinishMaybe() {
    x2bench::FDb &db = x2bench::_db;
    x2bench::FBenchtest *test = db.cur_benchtest;
    u64 sent = test ? test->run.pub_msgs * OtlpTraceSpans : 0;
    algo::UnTime now = algo::CurrUnTime();
    bool drained = db.lflanded >= sent;
    bool timeout = double(now.value - db.lfend.value) / 1e9 > db.cmdline.lfdrain;
    if (drained || timeout) {
        algo::aryptr<double> land = x2bench::lflandlat_Getary();
        std::sort(land.elems, land.elems + elems_N(land));
        prlog(db.cmdline.wname << " x2bench.lfland" << Keyval("test", test ? strptr(test->benchtest) : strptr(""))
              << Keyval("sent", sent) << Keyval("landed", db.lflanded) << Keyval("lost", sent > db.lflanded ? sent - db.lflanded : 0)
              << Keyval("drained", drained ? "Y" : "N")
              << Keyval("wait_sec", double(now.value - db.lfend.value) / 1e9)
              << Keyval("land_p50_ms", LfQuantile(land, 0.5)) << Keyval("land_p90_ms", LfQuantile(land, 0.9))
              << Keyval("land_p99_ms", LfQuantile(land, 0.99)) << Keyval("land_max_ms", LfQuantile(land, 1)));
        if (!drained) {
            algo_lib::_db.exit_code = 1;
            prerr("x2bench.lflost" << Keyval("lost", sent - db.lflanded)
                  << Keyval("comment", "spans the test sent never landed in Langfuse within -lfdrain; check the relay userproc's x2otlp.status lines"));
        }
    }
    return drained || timeout;
}

// Mark the end of the last batch of the finished test; a second FinishTest of the test (a
// refused batch reported after its end) keeps the first mark.  The test waits
// then for its spans to land in Langfuse, and the count step goes to the next test when the
// wait ends (lfcount_Step).
void x2bench::LfMarkEnd() {
    if (x2bench::_db.lfend == algo::UnTime()) {
        x2bench::_db.lfend = algo::CurrUnTime();
    }
}
