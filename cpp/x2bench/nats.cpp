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
// Source: cpp/x2bench/nats.cpp
//
// The reference NATS client moves a nats stage's traffic.  `nats` is the natscli
// binary, which embeds nats.go, so a facade run measures what an ordinary NATS
// client gets from the gateway.  The worker spawns one client per traf per batch;
// the client publishes or consumes its own count and writes its measurement to a
// csv, which the worker credits when it reaps the client.  `dev.extpkg nats`
// installs the binary, and the x2w image carries it.  Two axes of a native run do
// not exist over nats: a pace profile, since the client's only pacing is a sleep
// between publishes, and ack:Y as a message type, which is the choice between
// `pub sync` and `pub async`.  DeriveTopo refuses a test that asks for what the
// client cannot carry.
//

#include "include/algo.h"
#include "include/x2bench.h"
#include "include/lib_x2cli.h"
#include "include/lib_netio.h"
#include "include/lib_netio.inl.h"

// TRUE when this worker moves its measured traffic over the NATS facade: the
// run was given -netproto:nats, and the orchestrator passed it down on the
// command line.
bool x2bench::NatsNetprotoQ() {
    return x2bench::_db.cmdline.netproto == dev_Netproto_netproto_nats;
}

// The NATS subject a bench stream PATH names: the gateway maps a subject's dots
// to slashes, so a path's slashes map back to dots.
static tempstr SubjectOfPath(algo::strptr path) {
    tempstr ret;
    algo::strptr rest = path;
    while (ch_N(rest) > 0 && rest.elems[0] == '/') {
        rest = RestFrom(rest,1);
    }
    ind_beg(algo::Sep_curs, token, rest, '/') {
        if (ch_N(ret) > 0) {
            ret << ".";
        }
        ret << token;
    }ind_end;
    return ret;
}

// The JetStream stream name for a bench stream PATH.  A stream name admits
// neither dots nor slashes, so the path's components join with dashes.
static tempstr JsstreamOfPath(algo::strptr path) {
    tempstr ret;
    algo::strptr rest = path;
    while (ch_N(rest) > 0 && rest.elems[0] == '/') {
        rest = RestFrom(rest,1);
    }
    ind_beg(algo::Sep_curs, token, rest, '/') {
        if (ch_N(ret) > 0) {
            ret << "-";
        }
        ret << token;
    }ind_end;
    return ret;
}

// The address of a gateway's NATS port, or an empty one when the cluster reports
// none that resolves.  The orchestrator takes the first answer, since a JetStream
// stream is cluster-wide and any gateway serves it.
static ietf::Ipport NatsGw() {
    ietf::Ipport ret;
    ind_beg(x2bench::_db_gwport_curs, row, x2bench::_db) {
        if (!ret.port && !x2bench::CtrlGwportQ(row) && row.port != 0
            && x2db::GwprotoPkey(gwproto_Get(row)) == dev_Netproto_netproto_nats) {
            ietf::Ipport addr;
            bool resolved = lib_netio::ResolveMaybe(tempstr()<<row.intf<<":"<<row.port, addr);
            ret = resolved ? addr : ret;
        }
    }ind_end;
    return ret;
}

// Resolve the client this worker's traffic rides, and check the orchestrator
// told it where the facade is.  Both are conditions of the run, so answer them
// once at startup; a worker that found either at its first batch would publish
// nothing and report a stall whose cause is named nowhere.  The release's own
// client comes first: x2rel stages dev.extpkg nats into every x2w release and a
// worker on a node runs with that release as its working directory, so
// `usr/bin/nats` there is the pinned version, where each node's PATH could differ
// within one run.  A workstation run takes the installed client, and the line says
// which one was found.
void x2bench::NatsInit() {
    vrfy(x2bench::_db.cmdline.datagw != "",
         "x2bench: a worker on a facade netproto is given its data endpoint as -datagw");
    ch_RemoveAll(x2bench::_db.natscli);
    if (algo::FileQ("usr/bin/nats")) {
        x2bench::_db.natscli << "usr/bin/nats";
    } else {
        command::bash_proc bash;
        bash.cmd.c << "command -v nats >/dev/null";
        vrfy(lib_x2cli::ChildRun(bash) == 0,
             "x2bench: no nats client here; x2rel stages it into a release from x2db.prodpkg");
        x2bench::_db.natscli << "nats";
    }
    // Sixteen workers would print sixteen identical lines, so keep it under -verbose,
    // named by its worker.
    verblog(x2bench::_db.cmdline.wname<<" x2bench.natscli"
            <<Keyval("nats",x2bench::_db.natscli));
}

// Count a publish the cluster refused, under the x2 reason that matches what the
// client reported, and log TEXT beside it.  The batch's reject count ends the run,
// and its reason reads as it does in any x2 bench.  Three refusals have an exact
// x2 counterpart: a payload above the allowance, a subject the session may not
// write, and an operation the gateway does not serve.  Everything else keeps the
// last reading, so the verbatim text is logged, the only full account of the
// refusal.
static void NatsReject(algo::strptr text) {
    x2::Reason reason(x2_Reason_Unsupported_operation);
    if (algo::FindStr(text,"Maximum Payload") >= 0) {
        reason = x2::Reason(x2_Reason_Message_too_large);
    } else if (algo::FindStr(text,"Permissions Violation") >= 0 || algo::FindStr(text,"Authorization") >= 0) {
        reason = x2::Reason(x2_Reason_Unauthorized);
    }
    prerr("x2bench.nats_err"<<Keyval("text",text)<<Keyval("reason",reason));
    if (x2bench::FBatch *batch = x2bench::zd_batch_First()) {
        batch->n_reject++;
        x2bench::FoldReason(batch->reason, reason);
    }
}

// Where TRAF's client writes what it says, beside where it writes what it
// measured.  Deriving one path from the other keeps a batch's two files together
// and named for the same traf, batch and side.
static tempstr NatsErrPath(x2bench::FTraf &traf) {
    tempstr ret;
    ret << algo::Pathcomp(traf.csv, ".RL") << ".err";
    return ret;
}

// The shell line that moves TRAF's traffic for the open batch.  A publisher runs
// `bench js pub` in the mode -ack picked: sync waits for each ack, the
// acklevel-1 guarantee of the native path, and async pipelines them.  The client
// counts bytes from the payload size it is told, the current test's.  A reader
// runs `bench js consume` on a durable consumer of its own, so the next batch
// continues where this one stopped; an ephemeral consumer would re-read the
// stream from its start every batch.  The client does not create that consumer, so
// the line creates it first and ignores the error that says it exists, which every
// batch after the first gets.
static tempstr NatsScript(x2bench::FTraf &traf, algo::strptr stream, algo::strptr subject) {
    tempstr ret;
    // the words of -client_opts, each quoted for the shell, follow each client command,
    // before the flags x2bench sets and after the endpoint (-s), which an -s word replaces
    tempstr extra;
    algo::StringAry client_opts;
    x2bench::ClientOptsAppend(client_opts);
    ind_beg(algo::StringAry_ary_curs, word, client_opts) {
        extra << " " << strptr_ToBash(word);
    }ind_end;
    tempstr server;
    server << x2bench::_db.natscli << " -s nats://" << x2bench::_db.cmdline.datagw;
    // A client narrates its start and stats on stderr, which would bury the run's
    // figures across the ssh pipe.  Drop stdout and send stderr to a file beside the
    // measurement, read back on failure as one x2bench line.  -verbose keeps both.
    tempstr quiet;
    if (!algo_lib::_db.cmdline.verbose) {
        quiet << " >/dev/null 2>" << NatsErrPath(traf);
    }
    if (traf.write) {
        ret << server << " bench js pub "
            << (x2bench::_db.cmdline.ack ? "sync" : "async") << extra
            << " --clients=1 --msgs=" << traf.max_msgs
            << " --size=" << x2bench::_db.msg_size << "B"
            << " --stream=" << stream
            << " --no-progress --csv=" << traf.csv
            << " " << subject << quiet;
    } else {
        tempstr consumer;
        consumer << x2bench::_db.cmdline.wname << "-" << stream;
        // the client counts bytes from the size it was given, so a reader that named none
        // would report the client's default of 128 bytes whatever the run published
        ret << server << " consumer add" << extra << " " << stream << " " << consumer
            << " --filter=" << subject << " --ack=explicit --pull --defaults >/dev/null 2>&1; "
            << server << " bench js consume" << extra << " --clients=1 --msgs=" << traf.max_msgs
            << " --stream=" << stream << " --consumer=" << consumer
            << " --filter=" << subject
            << " --size=" << x2bench::_db.msg_size << "B"
            << " --no-progress --csv=" << traf.csv << quiet;
    }
    return ret;
}

// Start TRAF's client for the open batch and leave it running.  The call returns
// at once, because the client is a process that blocks on its own acks where a
// step may not, and cd_traf_reap notices it has finished.  The traf stays on the
// batch's active list until then, which holds the batch open.  The measurement
// file is removed first, since a client that fails to start would leave the
// previous batch's file, and crediting it would report that traffic twice.
void x2bench::NatsSpawnTraf(x2bench::FTraf &traf) {
    // A traf carries one client at a time.  A second would mean a batch was reported
    // without its traffic, and orphan the running client's measurement file.
    vrfy(!x2bench::cd_traf_reap_InLlistQ(traf), tempstr()
         <<"x2bench: a nats client for this traf is already running"
         <<Keyval("traf",traf.traf));
    x2bench::FBatch *batch = x2bench::zd_batch_First();
    tempstr stream  = JsstreamOfPath(traf.traf);
    tempstr subject = SubjectOfPath(traf.traf);
    traf.subject = subject;
    ch_RemoveAll(traf.csv);
    // The name carries the worker and the traf's side as well as the stream and batch,
    // since workers of one local run share a directory and a publisher and a reader of
    // one stream would write one file.
    traf.csv << algo::DirFileJoin(algo_lib::GetTempDir(),
                                  tempstr()<<x2bench::_db.cmdline.wname<<"-"<<stream
                                  <<(traf.write ? "-pub-" : "-sub-")
                                  <<(batch ? batch->batch_no : 0)<<".csv");
    (void)algo::DeleteFile(traf.csv);
    tempstr script = NatsScript(traf, stream, subject);
    ary_RemoveAll(traf.proc.args);
    ary_Alloc(traf.proc.args) = "bash";
    ary_Alloc(traf.proc.args) = "-c";
    ary_Alloc(traf.proc.args) = script;
    verblog("x2bench.nats_spawn"<<Keyval("traf",traf.traf)<<Keyval("cmd",script));
    // Its own process group, so the worker can take the shell and the client under it
    // together when it ends.
    traf.proc.pgroup = true;
    algo_lib::ProcStart(traf.proc); // ignore:x2cli_child the client runs beside the loop
    vrfy(traf.proc.pid > 0, tempstr()<<"x2bench: the nats client did not start"
         <<Keyval("traf",traf.traf));
    x2bench::cd_traf_reap_Insert(traf);
}

// Credit TRAF with what its client reported, and log the latency the client
// measured.  The csv's last row is the run: MsgCount, MsgBytes, MsgsPerSec,
// BytesPerSec, DurationSecs, and for a publisher the latency spread.  The bytes
// come from that row, because the client counts a publish and its ack separately
// and MsgCount reads double for a publisher.  Every message carries the same
// payload, so the traf is credited MsgBytes over the size the client was told
// (FDb.msg_size), and a client that moved less than its batch reports less, which
// the orchestrator's count check names.  A client that exited non-zero is a refused
// batch: the worker logs its last words as x2bench.nats_err and counts the reject,
// and the count check ends the run on the short count, naming this worker.
static void CreditTraf(x2bench::FTraf &traf) {
    int code = algo_lib::ProcExitCode(traf.proc);
    tempstr text = algo::FileToString(traf.csv, algo::FileFlags());
    tempstr row;
    ind_beg(algo::Line_curs, line, text) {
        if (ch_N(line) > 0 && line.elems[0] != '#') {
            row = line;
        }
    }ind_end;
    u64 n_byte = 0;
    tempstr lat;
    int idx = 0;
    ind_beg(algo::Sep_curs, field, row, ',') {
        if (idx == 3) {
            n_byte = algo::ParseU64(field, 0);
        } else if (idx == 6) {
            double_ReadStrptrMaybe(traf.dur_sec, field);
        } else if (idx == 8) {
            lat << "  " << Keyval("avg_usec", field);
        } else if (idx == 11) {
            lat << "  " << Keyval("p99_usec", field);
        }
        idx++;
    }ind_end;
    if (code == 0) {
        // A client that exited clean wrote its measurement, so an empty file means this
        // worker read the wrong path or read it twice.
        vrfy(n_byte > 0, tempstr()<<"x2bench: the nats client left no measurement"
             <<Keyval("traf",traf.traf)<<Keyval("csv",traf.csv));
        u64 n_msg = x2bench::_db.msg_size > 0 ? n_byte / x2bench::_db.msg_size : traf.max_msgs;
        traf.tot_msgs  += n_msg;
        traf.tot_bytes += n_byte;
        // One line per traf per batch is noise in front of a rate, so it is verbose-only.
        // It names its worker, since the traf does not say which publisher.
        verblog(x2bench::_db.cmdline.wname<<" x2bench.nats_run"
                <<Keyval("traf",traf.traf)<<Keyval("msgs",n_msg)
                <<Keyval("bytes",n_byte)<<Keyval("dur_sec",traf.dur_sec)<<lat);
    } else {
        // the client's own words say what the enum cannot, and they are in the file the
        // worker gave it, so the reject carries the last of them
        tempstr said;
        tempstr errtext = algo::FileToString(NatsErrPath(traf), algo::FileFlags());
        ind_beg(algo::Line_curs, line, errtext) {
            if (ch_N(line) > 0) {
                said = line;
            }
        }ind_end;
        NatsReject(tempstr()<<"nats client "<<algo::DescribeWaitStatus(traf.proc.status)
                   <<": "<<said);
    }
    (void)algo::DeleteFile(traf.csv);
    (void)algo::DeleteFile(NatsErrPath(traf));
}

// Kill whatever clients this worker still has running, as process groups: a client
// is a `bash -c` and the nats binary under it, so killing the shell alone would
// leave the publisher behind.  Called where the worker ends, because an orphaned
// client keeps publishing and the next run would measure its traffic too.
void x2bench::NatsKillClients() {
    ind_beg(x2bench::_db_cd_traf_reap_curs, traf, x2bench::_db) {
        algo_lib::ProcKill(traf.proc);
    }ind_end;
}

// Reap every nats client that has finished and credit what it reported, then close
// the batch if that was the last one it waited for.  The step recurs because a
// process exit has no descriptor to select on.  A traf leaves the batch's active
// list here, so the pass that credits the last traf emits the report.
void x2bench::cd_traf_reap_Step() {
    bool more = true;
    while (more) {
        more = false;
        ind_beg(x2bench::_db_cd_traf_reap_curs, traf, x2bench::_db) {
            if (algo_lib::ProcReapQ(traf.proc)) {
                x2bench::cd_traf_reap_Remove(traf);
                // an otlp batch runs otlptraf in turns until its count is sent (OtlpSpawnTraf)
                bool next = false;
                if (x2bench::OtlpNetprotoQ()) {
                    next = x2bench::OtlpCreditTraf(traf);
                } else {
                    CreditTraf(traf);
                }
                if (next) {
                    x2bench::OtlpSpawnTraf(traf);
                } else {
                    x2bench::zd_traf_active_Remove(traf);
                }
                more = true;
                break;
            }
        }ind_end;
    }
    x2bench::MaybeEmitReport();
}

// Create the JetStream stream that captures each of this test's bench subjects, so
// a publish to one is stored and acknowledged.  A subject no stream captures is
// dropped with a +OK, and a bench that skipped this would measure how fast the
// gateway discards and clear every gate downstream.  The orchestrator does this
// before the workers begin, sending every create at once in one script that waits
// for all: a create is a round trip of about half a second from outside the site,
// and 64 in a row held the orchestrator's connection silent for 30 s until the
// control gateway dropped it as idle.  Concurrent creates cost about one round
// trip.  A refused create names its stream on stderr, and the run stops.  The
// client is the reference one, so the facade serves the create an ordinary NATS
// client sends.
void x2bench::NatsCreateStreams() {
    ietf::Ipport gw = NatsGw();
    vrfy(gw.port != 0, "x2bench: the cluster reports no NATS gateway port for this test's streams");
    command::bash_proc bash;
    tempstr check;
    int i = 0;
    ind_beg(x2bench::_db_cd_stream_curs, stream, x2bench::_db) {
        tempstr name = JsstreamOfPath(stream.name);
        bash.cmd.c << "nats -s nats://" << gw << " stream add " << name
                   << " --subjects=" << SubjectOfPath(stream.name)
                   << " --defaults --replicas=1 --storage=file >/dev/null & p" << i << "=$!\n";
        check << "wait $p" << i << " || { echo " << strptr_ToBash(tempstr() << "x2bench.jsstream_refused  jsstream:" << name)
              << " >&2; fail=1; }\n";
        i++;
    }ind_end;
    bash.cmd.c << "fail=0\n" << check << "exit $fail\n";
    int status = lib_x2cli::ChildRun(bash);
    vrfy(status == 0, tempstr()<<"x2bench: JetStream stream create refused"
         <<Keyval("status",algo::DescribeWaitStatus(status)));
    ind_beg(x2bench::_db_cd_stream_curs, stream, x2bench::_db) {
        prlog("x2bench.jsstream"<<Keyval("jsstream",JsstreamOfPath(stream.name))<<Keyval("subject",SubjectOfPath(stream.name)));
    }ind_end;
}
