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
// The OTLP facade: an otlp run's producers export with otlptraf, the OTLP load sender, to
// x2gw's OTLP route, POST to the signal's path on the http ports (dev.netprotocarrier), and
// the route appends each export to the stream the x2db.otlpsink row of the token's
// principal names.  x2bench sets only what it measures: the endpoint, the units of an
// export (-batch), the exports (-max) and the rate.  Every other option, the signal
// included, comes from -client_opts, which x2bench never reads.  One message is one unit of
// otlptraf's -batch: a trace, a log record or a metric (report.otlptraf.n_unit).
// - The orchestrator makes one bench principal per stream before the workers begin
//   (OtlpProvision): the user, a write grant on the stream, the sink row, and a write
//   token that expires; the open directive hands each writer its stream's token
//   (otoken, right after its ostream).
// - The worker spawns one otlptraf per traf per batch (OtlpSpawnTraf), with the token
//   in the child's environment alone, never on argv, as one unit per message, and
//   credits the units and bytes of the exports the gateway took, from the
//   report.otlptraf line of its log, when it exits (OtlpCreditTraf).  A failed export
//   is a reject.
// - With -client_endpoint (or a benchtest's client_endpoint), the workers export to that url in place of
//   the gateway, with the credential -client_opts names (-basicauth), so a collector
//   outside X2 (a stock Langfuse) takes the same load; X2 only coordinates, no principal is
//   made, and the client gets no token.  An endpoint of kafka://<host>:<port> makes
//   otlptraf produce the records of the Collector's kafka exporter to that broker, such as
//   X2's own Kafka port.
// - A steady rate paces each traf with otlptraf's rate (-rate, in exports a second);
//   every other shape is refused, as for nats.

#include "include/algo.h"
#include "include/x2bench.h"
#include "include/lib_otlp.h"
#include "include/lib_x2cli.h"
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
// sink rows (lib_otlp::GetSinkRows): the stream's dedup window and the x2db.otlpsink row, written to /sys/req with x2write, and a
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
            rows << lib_otlp::GetSinkRows(stream.otlp_user, stream.name);
        }
    }ind_end;
    if (ch_N(rows) > 0) {
        tempstr path = tempstr() << "temp/x2bench/otlpsink." << getpid() << ".ssim";
        algo::StringToFile(rows, path);
        command::x2write x2write;
        x2write.gw = x2bench::_db.cmdline.gw;
        x2write.tlsconf = x2bench::_db.cmdline.tlsconf;
        x2write.env = x2bench::_db.cmdline.env;
        x2write.hbtimeout = x2bench::_db.cmdline.hbtimeout; // every connection of the run asks for it (X2cliCmdline)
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

// Check this worker's otlp setup: its endpoint, and the otlptraf client beside x2bench
// (bin/otlptraf, which every release that holds x2bench stages).  The endpoint is -datagw,
// which a worker without -client_endpoint must have; otlptraf checks an -client_endpoint when it starts.
void x2bench::OtlpInit() {
    vrfy(x2bench::_db.cmdline.client_endpoint != "" || x2bench::_db.cmdline.datagw != "",
         "x2bench: a worker on a facade netproto is given its data endpoint as -datagw");
    command::otlptraf otlptraf;
    algo::StringAry args;
    command::otlptraf_ToArgv(otlptraf, args);
    vrfy(algo::FileQ(ary_qFind(args, 0)), tempstr() << "x2bench: no otlptraf client here; build it (abt otlptraf -install) or stage it in the release"
         << Keyval("path", ary_qFind(args, 0)));
}

// Return TOKEN's Authorization header as OTEL_EXPORTER_OTLP_HEADERS takes it: otlptraf,
// as the OpenTelemetry SDKs do, splits it on ',' and the first '=', and percent-decodes
// the value, so every other byte is percent-encoded.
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

// Start TRAF's next otlptraf run for the open batch and leave it running, as a nats
// client runs (cd_traf_reap reaps it, and starts the next run while items remain).  A
// run sends whole exports of OtlpExportTraces units while that many remain, and then a
// run of one export carries the rest, so the batch sends its count exactly.  It sends at
// the traf's pace (unthrottled when it has none), to this worker's data gateway, signed
// with the traf's token, which reaches the child in its environment alone; under -client_endpoint,
// to that url, with no token.  The batch's time starts at its first
// run.  Stdout and stderr go to the traf's log (OtlpCreditTraf).
// Each export carries OtlpExportTraces units, so under otlptraf's defaults (two spans a
// trace) it fits the gateway's message allowance (topo maxpayload less a header reserve,
// 64 KB by default): an otlptraf span is about 70 bytes of protobuf, so a trace export is
// about 18 KB; a log record or a metric is about the size of a span.
// Units of one export: traces, log records or metrics
static const u64 OtlpExportTraces = 128;

void x2bench::OtlpSpawnTraf(x2bench::FTraf &traf) {
    vrfy(!x2bench::cd_traf_reap_InLlistQ(traf), tempstr()
         << "x2bench: an otlptraf for this traf is already running" << Keyval("traf", traf.traf));
    // under -client_endpoint the exports go to that url; else to this worker's gateway, signed
    // with the traf's token
    bool direct = x2bench::_db.cmdline.client_endpoint != "";
    vrfy(direct || traf.otlp_token != "", tempstr() << "x2bench: the open directive gave this traf no otlp token"
         << Keyval("traf", traf.traf));
    x2bench::FBatch *batch = x2bench::zd_batch_First();
    ch_RemoveAll(traf.csv);
    traf.csv << algo::DirFileJoin(algo_lib::GetTempDir(), tempstr() << x2bench::_db.cmdline.wname << "-"
                                  << algo::Pathcomp(traf.traf, "/RR") << "-otlp-" << (batch ? batch->batch_no : 0) << ".log");
    (void)algo::DeleteFile(traf.csv);
    u64 left = traf.max_msgs - traf.otlp_sent;
    command::otlptraf otlptraf;
    otlptraf.url = direct ? tempstr(x2bench::_db.cmdline.client_endpoint) : tempstr() << "http://" << x2bench::_db.cmdline.datagw;
    otlptraf.batch = u32(u64_Min(left, OtlpExportTraces));
    u64 nexport = left / otlptraf.batch;
    otlptraf.max = tempstr() << nexport;
    // a paced traf's rate in units; otlptraf's rate counts exports, and 0 runs unthrottled
    otlptraf.rate = tempstr() << (traf.pace.rate > 0 ? traf.pace.rate / double(otlptraf.batch) : 0.0);
    algo_lib::FProc &proc = traf.proc;
    // the program, the -client_opts words, then x2bench's own options, which win
    algo::StringAry own;
    command::otlptraf_ToArgv(otlptraf, own);
    ary_RemoveAll(proc.args);
    ary_Alloc(proc.args) = ary_qFind(own, 0);
    x2bench::ClientOptsAppend(proc.args);
    for (int i = 1; i < ary_N(own); i++) {
        ary_Alloc(proc.args) = ary_qFind(own, i);
    }
    proc.fstdin = "</dev/null";
    proc.fstdout = tempstr() << ">" << traf.csv;
    proc.fstderr = ">&1";
    proc.pgroup = true;
    tempstr header(direct ? tempstr() : OtlpHeaderEnv(traf.otlp_token));
    setenv(algo_lib::dev_envvar_OTEL_EXPORTER_OTLP_HEADERS, Zeroterm(header), 1);
    if (traf.otlp_sent == 0) {
        traf.spawn_time = algo::CurrUnTime();
    }
    traf.otlp_run = nexport * otlptraf.batch;
    traf.otlp_sent += traf.otlp_run;
    algo_lib::ProcStart(proc); // ignore:x2cli_child the client runs beside the loop
    unsetenv(algo_lib::dev_envvar_OTEL_EXPORTER_OTLP_HEADERS);
    vrfy(proc.pid > 0, tempstr() << "x2bench: otlptraf did not start" << Keyval("traf", traf.traf));
    x2bench::cd_traf_reap_Insert(traf);
}

// Count N items an otlptraf run lost, as rejects of the batch under the reason
// the words of the first match (a 401 or 403 is Unauthorized, a 413
// Message_too_large), and log TEXT, those words, beside it.
static void OtlpReject(algo::strptr text, u64 n) {
    x2::Reason reason(x2_Reason_Unsupported_operation);
    if (algo::FindStr(text, "413") >= 0) {
        reason = x2::Reason(x2_Reason_Message_too_large);
    } else if (algo::FindStr(text, "401") >= 0 || algo::FindStr(text, "403") >= 0) {
        reason = x2::Reason(x2_Reason_Unauthorized);
    }
    prerr("x2bench.otlp_err" << Keyval("text", text) << Keyval("reason", reason));
    if (x2bench::FBatch *batch = x2bench::zd_batch_First()) {
        batch->n_reject += n;
        x2bench::FoldReason(batch->reason, reason);
    }
}

// Credit TRAF with the items and bytes its otlptraf run sent and the gateway took: the
// units (report.otlptraf.n_unit: traces, log records or metrics) and the bytes of the
// report.otlptraf line of its log.  Each item the run was handed (FTraf.otlp_run) that the
// gateway did not take is a reject: under the reason of the first otlptraf.fail line when
// an export failed, with the log's last line when the run exited nonzero or wrote no
// report (one reject at least, even when every item landed), else with the two counts.  The batch's time runs from its first run's spawn to now.
// Return TRUE when the batch has items left for another run and this one lost none.
bool x2bench::OtlpCreditTraf(x2bench::FTraf &traf) {
    int code = algo_lib::ProcExitCode(traf.proc);
    report::otlptraf report;
    bool have_report = false;
    tempstr fail;
    tempstr last;
    ind_beg(algo::FileLine_curs, line, traf.csv) {
        if (algo::StartsWithQ(line, "report.otlptraf")) {
            have_report = report::otlptraf_ReadStrptrMaybe(report, line);
        } else if (fail == "" && algo::StartsWithQ(line, "otlptraf.fail")) {
            fail = line;
        }
        if (ch_N(line) > 0) {
            last = line;
        }
    }ind_end;
    // one message is one unit of otlptraf's -batch
    u64 n_msg = report.n_unit;
    // every item the run was handed and the gateway did not take is a reject, in items: the
    // items of a failed export, or the rest of a run that died.  A run under -max defers no
    // export for good (a later tick sends it), so a clean run that comes up short is a
    // defect of otlptraf, rejected with the counts
    u64 n_short = traf.otlp_run > n_msg ? traf.otlp_run - n_msg : 0;
    if (report.n_fail > 0) {
        OtlpReject(fail, n_short);
    } else if (code != 0 || !have_report) {
        OtlpReject(tempstr() << "otlptraf " << algo::DescribeWaitStatus(traf.proc.status) << ": " << last, u64_Max(n_short, 1));
    } else if (n_short > 0) {
        OtlpReject(tempstr() << "otlptraf delivered " << n_msg << " of " << traf.otlp_run << " items", n_short);
    }
    traf.tot_msgs += n_msg;
    traf.tot_bytes += report.n_byte;
    traf.dur_sec = double(algo::CurrUnTime().value - traf.spawn_time.value) / 1e9;
    verblog(x2bench::_db.cmdline.wname << " x2bench.otlp_run" << Keyval("traf", traf.traf)
            << Keyval("items", n_msg) << Keyval("bytes", report.n_byte) << Keyval("dur_sec", traf.dur_sec));
    (void)algo::DeleteFile(traf.csv);
    return code == 0 && have_report && n_short == 0 && traf.otlp_sent < traf.max_msgs;
}
