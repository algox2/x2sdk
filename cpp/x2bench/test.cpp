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
// Source: cpp/x2bench/test.cpp
//
// Test queue: the orchestrator runs a queue of benchtests over one persistent
// worker pool.  The atfdb.benchtest, atfdb.benchenv and atfdb.benchcap catalogs
// are in memory as finput pools, and each benchcap reaches its benchtest and
// benchenv by pointer.  zd_active_benchtest is the work-remaining queue: driver
// mode (-benchtest:<regx>) queues every matching benchtest, cmp mode queues the
// benchtest behind each benchcap on this environment, and an empty -benchtest
// synthesizes one from the cmdline.  Each test loads its spec into the cmdline,
// creates its streams, reconciles its participants, runs its batches and records
// the achieved throughput.  -nrep replays the queue, and every pass of a test
// keeps its run (pass_run).  When the last pass ends, the pool quits and, in
// driver mode, a table prints each figure's median over the passes; cmp gates that
// median against a floor at the benchcap's floor fraction of its mbsec (-cmpthresh,
// default 0.85, when the row holds 0), and capture adds it as a benchrun row of
// which the benchcap is the median.  One pass is one draw from a noisy
// cluster, and a median ignores the rare pass that collapses.  A test's topology is its set of atfdb.benchflow rows, one per hop, and
// the whole pipeline runs at once.

#include "include/algo.h"
#include "include/x2bench.h"
#include "include/gen/atfdb_gen.h"
#include "include/gen/x2rest_gen.h"
#include "include/gen/x2rest_gen.inl.h"
#include "include/lib_x2cli.h"
#include <algorithm>

// Ask the cluster, before TEST runs, which txn cache it is about to be measured
// against, when the test states one; the answer reaches the reading through
// VerbDone.  A test needs its atfdb.benchtopo row, which is sparse: only the
// refill tests have one, so no row is the ordinary case and asks nothing.  A
// refill test's reads must come from the store, which holds when the txn cache is
// too small to have kept the records, and the row states that cache.
// This asserts and does not enforce, because an instrument that reconfigured what
// it measures could not be read as evidence about either.  The env is deployed
// with the cache (a .rxsmall benchenv such as dev2.rxsmall), and the run report
// carries the cache it ran against, so a figure stays with its conditions.  A
// mismatch is logged as x2bench.wrong_cluster and the test runs anyway.  The cache
// is read from the cluster because it is the only account of what the run held.
// A probe reaches every txn and returns one cache_max per process; take the
// largest, the depth that decides the premise, since a premise satisfied against
// the deepest cache is satisfied against every other.
static void ProbeRxCache(x2bench::FBenchtest &test) {
    u32 need_mb = test.c_benchtopo ? test.c_benchtopo->rxcachemb : 0;
    if (need_mb > 0) {
        x2bench::SendVerb(x2bench_Purpose_probe, "txn -ssim", &test);
    }
}

// Queue every benchtest whose key matches -benchtest, in catalog order, so tests
// sharing a requirement run consecutively when their keys sort together.
// zd_active_benchtest is the work-remaining subset this invocation runs.  Every
// match is queued, since a cluster in the wrong state is a fact to report on the
// measurement and not a reason to refuse it; an empty queue means only that the
// regx matched no row.
static void QueueBenchtests() {
    ind_beg(x2bench::_db_benchtest_curs, test, x2bench::_db) {
        if (Regx_Match(x2bench::_db.cmdline.benchtest, test.benchtest)) {
            x2bench::zd_active_benchtest_Insert(test);
        }
    }ind_end;
}

// Copy each atfdb.benchcapopt row onto the benchcap it extends, as its client_endpoint and
// client_opts.  The table is sparse: a baseline captured with no such option has no row
// and keeps both empty.  A row whose key names no benchcap stops x2bench, naming the key.
void x2bench::LoadBenchcapopt() {
    ind_beg(x2bench::_db_benchcapopt_curs, row, x2bench::_db) {
        x2bench::FBenchcap *cap = x2bench::ind_benchcap_Find(row.benchcap);
        vrfy(cap, tempstr() << "x2bench.benchcapopt_orphan" << Keyval("benchcap", row.benchcap)
             << Keyval("comment", "no atfdb.benchcap row has this key"));
        cap->client_endpoint = row.client_endpoint;
        cap->client_opts = row.client_opts;
    }ind_end;
}

// Stop x2bench when CAP was captured with other client options than its benchtest row
// names now: its figures measured another load, so a cmp against them, or a capture or
// rewrite that adds runs of the new load to its median, would be wrong.  The remedy
// deletes the benchcap, and with it its runs and its benchcapopt row.
static void CheckBenchcapopt(x2bench::FBenchcap &cap) {
    vrfy(!cap.p_benchtest
         || (cap.client_endpoint == cap.p_benchtest->client_endpoint && cap.client_opts == cap.p_benchtest->client_opts), tempstr()
         << "x2bench.benchcapopt_changed" << Keyval("benchcap", cap.benchcap)
         << Keyval("cap_client_endpoint", cap.client_endpoint) << Keyval("cap_client_opts", cap.client_opts)
         << Keyval("client_endpoint", cap.p_benchtest->client_endpoint) << Keyval("client_opts", cap.p_benchtest->client_opts)
         << Keyval("comment", tempstr() << "the row changed its client options since the capture; drop the baseline with acr -del "
                   << strptr_ToBash(tempstr() << "atfdb.benchcap:" << cap.benchcap) << " -write, then capture again"));
}

// Write into TEXT the atfdb.benchcapopt row of benchcap KEY for CLIENT_ENDPOINT and
// CLIENT_OPTS.  With both empty the key gets no row, and a row it has goes into DELOPT,
// so the table stays sparse and its row always matches the benchcap's figures.
static void WriteBenchcapopt(algo::strptr key, algo::strptr client_endpoint, algo::strptr client_opts, algo::cstring &text, algo::cstring &delopt) {
    x2bench::FBenchcap *cap = x2bench::ind_benchcap_Find(key);
    if (client_endpoint != "" || client_opts != "") {
        text << "atfdb.benchcapopt" <<Keyval("benchcap",key)
             <<Keyval("client_endpoint",client_endpoint) <<Keyval("client_opts",client_opts) << eol;
    } else if (cap && (cap->client_endpoint != "" || cap->client_opts != "")) {
        delopt << (delopt == "" ? "" : "|") << key;
    }
}

// TRUE when CAP is a baseline of its benchtest on this environment, in the test's protocol.
static bool BaselineQ(x2bench::FBenchcap &cap) {
    return cap.p_benchenv && cap.p_benchtest
        && cap.p_benchenv->benchenv == x2bench::_db.capname
        && netproto_Get(cap) == cap.p_benchtest->netproto;
}

// cmp mode: the captured baselines are the work.  Walk the benchcap pool and queue
// the benchtest behind each benchcap on this environment
// (p_benchenv->benchenv == capname) whose name matches -benchtest; its baselines
// reach it in LoadBenchcaps.  A benchtest with no benchcap for the environment has
// no reference to compare against and never runs, and an x2bench.nobaseline line
// names it, because a gate whose catalog grew past its captures would otherwise
// check fewer tests than it selects and still read as a pass.
static void QueueBenchcaps() {
    ind_beg(x2bench::_db_benchcap_curs, cap, x2bench::_db) {
        if (BaselineQ(cap)
            && Regx_Match(x2bench::_db.cmdline.benchtest, cap.p_benchtest->benchtest)) {
            x2bench::zd_active_benchtest_Insert(*cap.p_benchtest);
        }
    }ind_end;
    ind_beg(x2bench::_db_benchtest_curs, test, x2bench::_db) {
        if (Regx_Match(x2bench::_db.cmdline.benchtest, test.benchtest)
            && !x2bench::zd_active_benchtest_InLlistQ(test)) {
            prlog("x2bench.nobaseline"
                  <<Keyval("benchtest",test.benchtest)
                  <<Keyval("name",x2bench::_db.capname)
                  <<Keyval("comment","selected, but no benchcap for this environment; not checked"));
        }
    }ind_end;
}

// Return the benchcap key a measurement of TEST lands under:
// <netproto>-<benchtest>/<env>, the test's protocol, the test and the environment, least
// variable first.  A measurement is of all three, so a facade rate filed under a
// native floor would read as a regression on every run.
static tempstr BenchcapKey(x2bench::FBenchtest &test) {
    tempstr ret;
    ret << test.netproto << "-" << test.benchtest << "/" << x2bench::_db.capname;
    return ret;
}

// Resolve the benchcap env key: -name, defaulting to the name the addressed
// cluster gave itself on connect (ProbeCluster); -list has no such name.
// -mode:capture writes under <netproto>-<test>/<key>, -mode:cmp gates against it,
// -mode:list displays it.  An empty result leaves capture/cmp nothing to act on; warn.
// An env can be gated against another env's baselines: two CI clusters built alike
// on the same hosts share one set of numbers captured on a third cluster, which an
// atfdb.benchbasis row names.  So cmp and list read the basis's baselines, and an
// x2bench.basis line says so.  A capture under an env that has a basis would store
// numbers nothing reads, so it is refused.
// A capture is also refused when the cluster names another env or variant than its
// key: -name:dc1-1.eth against dc1-2 would file dc1-2's rows as dc1-1's, and
// -name:dc1-2 against its eth variant would file ethernet figures as the IB
// variant's.  The cluster names itself on connect (its x2env var), which a deploy
// with nickname:<variant> in its topo_opts sets to the variant (dc1-2.eth) and a
// plain deploy leaves at the bare env, so the key has to equal that name.  A cluster
// that names none is not checked.  Both refusals say which cluster the capture has
// to run on.
// TRUE when RUNID is empty (the capture names its run by the UTC time) or has that
// time's form, YYYYMMDDTHHMMSS: -nkeep keeps the runs whose ids sort last as strings,
// a benchrun key holds the id after its benchcap key, and the acr query that deletes
// old runs names each id, so an id of any other form would sort wrongly or widen it.
static bool RunidValidQ(algo::strptr runid) {
    bool ret = runid.n_elems == 0;
    if (runid.n_elems == 15) {
        ret = true;
        for (int i = 0; i < 15; i++) {
            ret = ret && (i == 8 ? runid.elems[i] == 'T' : algo_lib::DigitCharQ(runid.elems[i]));
        }
    }
    return ret;
}

void x2bench::ResolveCapname() {
    algo::strptr x2env = x2bench::_db.clustername;
    vrfy(RunidValidQ(x2bench::_db.cmdline.runid), tempstr() << "x2bench.bad_runid"
         << Keyval("runid",x2bench::_db.cmdline.runid)
         << Keyval("comment","a run id is the UTC time of the run, YYYYMMDDTHHMMSS; leave -runid empty for now"));
    x2bench::_db.capname = x2bench::_db.cmdline.name;
    if (x2bench::_db.capname == "") {
        x2bench::_db.capname = x2env;
    }
    bool capture = x2bench::_db.cmdline.mode == command_x2bench_mode_capture
        || x2bench::_db.cmdline.mode == command_x2bench_mode_baseline;
    x2bench::FBenchbasis *benchbasis = x2bench::ind_benchbasis_Find(x2bench::_db.capname);
    bool listing = x2bench::_db.cmdline.mode == command_x2bench_mode_list;
    if (x2bench::_db.capname == "" && !listing) {
        prlog("x2bench.uncalibrated"<<Keyval("comment","no -name and the cluster reports no name; nothing to capture to / compare against"));
    } else if (benchbasis && capture) {
        vrfy(false, tempstr()
             <<"x2bench.capture_basis"
             <<Keyval("name",x2bench::_db.capname)
             <<Keyval("basis",benchbasis->basis)
             <<Keyval("comment",tempstr()<<"this env is gated against its basis's baselines; capture on the basis cluster: "
                      <<"x2bench -name:"<<benchbasis->basis<<" -mode:capture -benchtest:<regx>"));
    } else if (capture && x2env != "" && x2env != x2bench::_db.capname) {
        vrfy(false, tempstr()
             <<"x2bench.capture_elsewhere"
             <<Keyval("name",x2bench::_db.capname)
             <<Keyval("cluster",x2env)
             <<Keyval("comment",tempstr()<<"the key names another env or variant than the cluster this runs on; deploy the cluster with "
                      <<"topo_opts nickname:"<<x2bench::_db.capname<<", then capture on it"));
    } else if (benchbasis) {
        prlog("x2bench.basis"
              <<Keyval("name",x2bench::_db.capname)
              <<Keyval("basis",benchbasis->basis));
        x2bench::_db.capname = benchbasis->basis;
    }
}

// Resolve each test's benchcap baselines for this environment: copy every figure
// of each benchcap of the test's protocol whose p_benchenv is capname onto its benchtest.  It runs once,
// when the queue is built, so every pass is judged against the same baselines:
// cmp gates the medians, -cmptime sizes a test by its MB/s, capture prints them as
// the old values on overwrite, and list mode displays them.  A test with no
// benchcap for the environment (or an empty capname) keeps 0 in each.
static void LoadBenchcaps() {
    bool gate = x2bench::_db.cmdline.mode == command_x2bench_mode_capture
        || x2bench::_db.cmdline.mode == command_x2bench_mode_cmp;
    if (x2bench::_db.capname != "") {
        ind_beg(x2bench::_db_benchcap_curs, cap, x2bench::_db) {
            if (gate && BaselineQ(cap) && x2bench::zd_active_benchtest_InLlistQ(*cap.p_benchtest)) {
                CheckBenchcapopt(cap);
            }
            if (BaselineQ(cap)) {
                cap.p_benchtest->cap_sub_mbsec = cap.sub_mbsec;
                cap.p_benchtest->cap_pub_mbsec = cap.pub_mbsec;
                cap.p_benchtest->cap_cold      = cap.cold;
                cap.p_benchtest->cap_lat_p50_us = cap.lat_p50_us;
                cap.p_benchtest->cap_lat_p99_us = cap.lat_p99_us;
                cap.p_benchtest->cap_pub_thresh = cap.pub_thresh;
                cap.p_benchtest->cap_sub_thresh = cap.sub_thresh;
            }
        }ind_end;
    }
}

// Shrink each queued test's nmsg so a cmp run takes at most -cmptime seconds at
// the test's captured throughput.  nmsg counts what the producers publish, so
// cmptime seconds covers cmptime*cap_pub_mbsec*1e6/msg_size messages.  Only the
// achieved MB/s gates (PrintResults) and throughput does not depend on run length,
// so a 30-second run gives the pass/fail of a full one.  A test with no publish
// baseline falls back to the delivered one, which overstates the rate under a
// fanout and so only shortens the run further.  Tests with neither keep their full
// length; nmsg never drops below one per batch.
static void CapForCmptime() {
    u32 cmptime = x2bench::_db.cmdline.cmptime;
    ind_beg(x2bench::_db_zd_active_benchtest_curs, test, x2bench::_db) {
        u64 msgsize = algo::ParseSize(test.msgsize);
        double rate = test.cap_pub_mbsec > 0 ? test.cap_pub_mbsec : test.cap_sub_mbsec;
        if (cmptime > 0 && rate > 0 && msgsize > 0) {
            u64 orig   = algo::ParseSize(test.nmsg);
            u64 capped = u64(double(cmptime) * rate * 1e6 / double(msgsize));
            u32 nbatch = test.nbatch > 0 ? test.nbatch : 1;
            if (capped < nbatch) {
                capped = nbatch;
            }
            if (capped < orig) {
                test.nmsg = tempstr() << capped;
                prlog("x2bench.cmptime"
                      <<Keyval("test",test.benchtest)
                      <<Keyval("orig_nmsg",orig)
                      <<Keyval("capped_nmsg",capped)
                      <<Keyval("cmptime",cmptime)
                      <<Keyval("cap_mbsec",rate));
            }
        }
    }ind_end;
}

// TRUE when TEST measures latency (atfdb.benchtest gate:latency), FALSE when it
// measures throughput.  A saturated throughput test's latency is its backlog
// depth and a paced latency test's MB/s echoes its pace, so each test is captured
// and gated on one.
static bool LatGateQ(x2bench::FBenchtest &test) {
    return test.gate == x2bench::atfdb_benchgate_latency;
}

// Return the floor in MB/s that a run of TEST must reach on a rate whose
// captured baseline is CAP: CAP times THRESH, the fraction the capture derived
// from its runs' spread (WriteBaseline), or times -cmpthresh when THRESH is 0,
// for a throughput test; and 0, which gates nothing, for a latency test.
static double GetFloor(x2bench::FBenchtest &test, double cap, double thresh) {
    return LatGateQ(test) ? 0 : cap * (thresh > 0 ? thresh : x2bench::_db.cmdline.cmpthresh);
}

// Return the ceiling in usec that a run of TEST must stay under on a latency
// whose captured baseline is CAP: CAP times MULT (-cmplat for p50, -cmplat99 for
// p99) for a latency test, and 0, which gates nothing, for a throughput test.
static double GetCeil(x2bench::FBenchtest &test, double cap, double mult) {
    return LatGateQ(test) ? cap * mult : 0;
}

// Return the p50 ceiling of TEST in usec (GetCeil at -cmplat).
static double GetCeilP50(x2bench::FBenchtest &test) {
    return GetCeil(test, test.cap_lat_p50_us, x2bench::_db.cmdline.cmplat);
}

// Return the p99 ceiling of TEST in usec (GetCeil at -cmplat99).
static double GetCeilP99(x2bench::FBenchtest &test) {
    return GetCeil(test, test.cap_lat_p99_us, x2bench::_db.cmdline.cmplat99);
}

// TRUE when MEASURED reaches FLOOR, or FLOOR is 0.
static bool OverFloorQ(double measured, double floor) {
    return floor <= 0 || measured >= floor;
}

// TRUE when MEASURED, a latency in usec over NTIMED timed messages, is under
// CEIL, or CEIL is 0.  Against a ceiling a run that timed nothing fails, since a
// reader that stopped timing would otherwise pass every ceiling.
static bool UnderCeilQ(double measured, double ntimed, double ceil) {
    return ceil <= 0 || (ntimed > 0 && measured <= ceil);
}

// TRUE when TEST's figures hold the gate its benchtest states: SUB_MBSEC and
// PUB_MBSEC reach their floors on a throughput test, and LAT_P50 and LAT_P99,
// timed over LAT_NMSG messages, stay under their ceilings on a latency test.  A
// baseline of 0 leaves its figure ungated.  One pass's p99 is about its
// hundredth-worst message and host jitter sets it, so p99 takes the looser
// ceiling (-cmplat99): a slower path moves p50, and a stall in it moves p99.
static bool GateQ(x2bench::FBenchtest &test, double sub_mbsec, double pub_mbsec, double lat_p50, double lat_p99, double lat_nmsg) {
    return OverFloorQ(sub_mbsec, GetFloor(test, test.cap_sub_mbsec, test.cap_sub_thresh))
        && OverFloorQ(pub_mbsec, GetFloor(test, test.cap_pub_mbsec, test.cap_pub_thresh))
        && UnderCeilQ(lat_p50, lat_nmsg, GetCeilP50(test))
        && UnderCeilQ(lat_p99, lat_nmsg, GetCeilP99(test));
}

// TRUE when the last pass of TEST alone holds its gate (GateQ).  It decides
// nothing: a pass that misses prints the cluster's counters for the log.
static bool GateRunQ(x2bench::FBenchtest &test) {
    return GateQ(test, x2bench::GetSubMbSec(test.run), x2bench::GetPubMbSec(test.run), test.run.lat_p50_usec, test.run.lat_p99_usec, double(test.run.lat_nmsg));
}

// Return the p50 latency RUN timed, in usec (GetPassMedian).
static double GetLatP50(const report::x2bench_run &run) {
    return run.lat_p50_usec;
}

// Return the p99 latency RUN timed, in usec (GetPassMedian).
static double GetLatP99(const report::x2bench_run &run) {
    return run.lat_p99_usec;
}

// Return how many messages RUN timed for its latency figures (GetPassMedian).
static double GetLatNmsg(const report::x2bench_run &run) {
    return double(run.lat_nmsg);
}

// Return the median of the figures in median_val, sorting them, and 0 when it holds
// none.  An even count gives the mean of the middle two.
static double GetMedianVal() {
    algo::aryptr<double> val = x2bench::median_val_Getary();
    std::sort(val.elems, val.elems + val.n_elems);
    i64 n = val.n_elems;
    return n == 0 ? 0 : n % 2 == 1 ? val[n / 2] : (val[n / 2 - 1] + val[n / 2]) / 2;
}

// Return the median over TEST's passes (pass_run) of the figure GET reads from a
// pass's run, and 0 when no pass finished.  An even count of passes gives the
// mean of the middle two.  A median ignores the rare pass that collapses (a
// warm-up, a neighbor's burst), where a best-of or a mean would follow it.
static double GetPassMedian(x2bench::FBenchtest &test, double (*get)(const report::x2bench_run &run)) {
    x2bench::median_val_RemoveAll();
    ind_beg(x2bench::benchtest_pass_run_curs, run, test) {
        x2bench::median_val_Alloc() = get(run);
    }ind_end;
    return GetMedianVal();
}

// TRUE when most passes of TEST read cold, and FALSE when none finished.  The verdict
// follows the majority as the medians do, so one pass whose cache clear timed out or was
// refused (VerbDone) leaves the test judged.
static bool PassColdQ(x2bench::FBenchtest &test) {
    i64 npass = 0;
    i64 ncold = 0;
    ind_beg(x2bench::benchtest_pass_run_curs, run, test) {
        npass++;
        ncold += run.cold;
    }ind_end;
    return npass > 0 && ncold * 2 > npass;
}

// TRUE when the medians over TEST's passes hold its gate (GateQ): the verdict
// of a cmp.
static bool GatePassQ(x2bench::FBenchtest &test) {
    return GateQ(test, GetPassMedian(test, x2bench::GetSubMbSec), GetPassMedian(test, x2bench::GetPubMbSec)
                 , GetPassMedian(test, GetLatP50), GetPassMedian(test, GetLatP99), GetPassMedian(test, GetLatNmsg));
}

// Return the id of this capture's run (-runid), or the UTC time as YYYYMMDDTHHMMSS,
// which sorts a later run after an earlier one on every host.
static tempstr GetRunid() {
    tempstr ret(x2bench::_db.cmdline.runid);
    if (ret == "") {
        algo::TimeStruct_Print(algo::GetGMTimeStruct(algo::CurrUnTime()), ret, "%Y%m%dT%H%M%S");
    }
    return ret;
}

// TRUE when run id A sorts after run id B, which puts the newest run first.
static bool RunidNewerQ(const algo::cstring &a, const algo::cstring &b) {
    return b < a;
}

// The margin a floor keeps under a key's lowest run, as a fraction of its median.  A
// baseline holds a few runs, and the next run falls under the lowest of N runs about
// one time in N + 1, and on one CI env four clean runs of one key spread from 0.85 to 1.04
// of their median, so the floor sits 8% of the median under the lowest run.
static const double kRunMargin = 0.08;

// Return the floor fraction a baseline of NRUN runs whose median is MED and whose
// lowest run is MINRUN supports: the lowest run less kRunMargin, at most 0.90, and 0
// (the -cmpthresh default) under three runs or with no figure.  The gate then fails a
// drop of 1 - fraction, and passes every run it was derived from.
static double GetRunThresh(double minrun, double med, u32 nrun) {
    return nrun >= 3 && med > 0 ? double_Min(0.90, minrun / med - kRunMargin) : 0;
}

// The lowest floor fraction a baseline row takes from its runs' spread: a floor at
// 0.75 still fails a drop of 25%.  A key whose spread puts it under -cmpthresh and at
// or above this bound takes its spread, since its own clean runs read that low; one
// under the bound keeps 0 (-cmpthresh) and fails the capture.
static const double kSpreadMin = 0.75;

// Write into TEXT the atfdb.benchcap row of KEY, and its atfdb.benchcapopt row for
// CLIENT_ENDPOINT and CLIENT_OPTS (WriteBenchcapopt, DELOPT), from its newest -nkeep benchrun rows
// (x2bench.FDb.benchrun, which the capture extended with its own run), and add the key
// of each older row to DEL.  A key with no run (a latency key, or a baseline taken
// before benchrun existed) gets no row, so its figures stay.  The row's pub_mbsec and
// sub_mbsec are the medians of the runs' medians, nrun and npass count the runs and
// their passes, cold is the runs' majority, and pub_thresh and sub_thresh come from the runs' spread (GetRunThresh).  A
// fraction under -cmpthresh lets the gate pass a drop larger than the default floor
// catches, so x2bench names it: from kSpreadMin up the row takes it and x2bench prints
// x2bench.spread_low with the drop it catches, since a floor above a key's own clean
// runs fails them; under kSpreadMin the row keeps 0 (the gate takes -cmpthresh), and
// x2bench prints x2bench.spread_wide and sets exit code 1.  Returns the runs used.
static u32 WriteBaseline(algo::strptr key, algo::strptr client_endpoint, algo::strptr client_opts, algo::cstring &text, algo::cstring &del, algo::cstring &delopt) {
    ary_RemoveAll(x2bench::_db.baserun);
    ind_beg(x2bench::_db_benchrun_curs, run, x2bench::_db) if (benchcap_Get(run) == key) {
        ary_Alloc(x2bench::_db.baserun) = run_Get(run);
    }ind_end;
    algo::aryptr<algo::cstring> runid = ary_Getary(x2bench::_db.baserun);
    std::sort(runid.elems, runid.elems + runid.n_elems, RunidNewerQ);
    u32 nrun = u32(i64_Min(i64(x2bench::_db.cmdline.nkeep), runid.n_elems));
    if (nrun > 0) {
        double fig[2] = {0, 0};
        double minrun[2] = {0, 0};
        u32 npass = 0;
        u32 ncold = 0;
        for (int side = 0; side < 2; side++) {
            x2bench::median_val_RemoveAll();
            for (u32 i = 0; i < nrun; i++) {
                x2bench::FBenchrun &run = x2bench::ind_benchrun_FindX(tempstr() << key << "@" << runid[i]);
                double val = side == 0 ? run.pub_mbsec : run.sub_mbsec;
                x2bench::median_val_Alloc() = val;
                minrun[side] = i == 0 ? val : double_Min(minrun[side], val);
                npass += side == 0 ? run.npass : 0;
                ncold += side == 0 ? run.cold : 0;
            }
            fig[side] = GetMedianVal();
        }
        for (i64 i = nrun; i < runid.n_elems; i++) {
            del << (del == "" ? "" : "|") << key << "@" << runid[i];
        }
        double cmpthresh = x2bench::_db.cmdline.cmpthresh;
        double pub_spread = GetRunThresh(minrun[0], fig[0], nrun);
        double sub_spread = GetRunThresh(minrun[1], fig[1], nrun);
        // a side with a median from three runs on is measured; a run at 0 MB/s puts its fraction under 0
        bool pub_wide = nrun >= 3 && fig[0] > 0 && pub_spread < kSpreadMin;
        bool sub_wide = nrun >= 3 && fig[1] > 0 && sub_spread < kSpreadMin;
        bool pub_low = !pub_wide && pub_spread > 0 && pub_spread < cmpthresh;
        bool sub_low = !sub_wide && sub_spread > 0 && sub_spread < cmpthresh;
        double pub_thresh = pub_wide ? 0 : pub_spread;
        double sub_thresh = sub_wide ? 0 : sub_spread;
        text << "atfdb.benchcap" <<Keyval("benchcap",key) <<Keyval("pub_mbsec",fig[0]) <<Keyval("sub_mbsec",fig[1])
             <<Keyval("cold",ncold * 2 > nrun) <<Keyval("nrun",nrun) <<Keyval("npass",npass)
             <<Keyval("pub_thresh",pub_thresh) <<Keyval("sub_thresh",sub_thresh) << eol;
        WriteBenchcapopt(key, client_endpoint, client_opts, text, delopt);
        prlog("x2bench.baseline"
              <<Keyval("benchcap",key)
              <<Keyval("nrun",nrun)
              <<Keyval("npass",npass)
              <<Keyval("pub_mbsec",fig[0])
              <<Keyval("pub_thresh",pub_thresh)
              <<Keyval("sub_mbsec",fig[1])
              <<Keyval("sub_thresh",sub_thresh)
              <<Keyval("ndel",runid.n_elems - nrun));
        if (pub_low || sub_low) {
            prlog("x2bench.spread_low"
                  <<Keyval("benchcap",key)
                  <<Keyval("pub_thresh",pub_thresh)
                  <<Keyval("sub_thresh",sub_thresh)
                  <<Keyval("cmpthresh",cmpthresh)
                  <<Keyval("comment","the key's clean runs spread under -cmpthresh, so its floor sits below its lowest run and fails a drop of 1 - thresh"));
        }
        if (pub_wide || sub_wide) {
            prerr("x2bench.spread_wide"
                  <<Keyval("benchcap",key)
                  <<Keyval("pub_spread",pub_spread)
                  <<Keyval("sub_spread",sub_spread)
                  <<Keyval("spread_min",kSpreadMin)
                  <<Keyval("comment","the runs spread wider than the lowest floor fraction allows, so the baseline keeps the -cmpthresh floor; capture more runs on a quieter env"));
            algo_lib::_db.exit_code = 1;
        }
    }
    return nrun;
}

// Write the captured baselines into the ssim database the run read (-in), in one acr
// merge, then delete the benchrun rows past -nkeep and the atfdb.benchcapopt rows of
// baselines now captured with no client options.  The merge also writes the benchcapopt
// row of each baseline captured with some (WriteBenchcapopt).  A throughput test of the queue
// adds a benchrun row under <netproto>-<test>/<capname>@<runid> with its medians over
// this run's passes, and its benchcap row becomes the baseline of that key's newest
// runs (WriteBaseline), so one lucky run moves a baseline by one sample and a key
// holds at most -nkeep runs.  A latency test writes its median p50 and p99 over the
// passes into its benchcap row.  -mode:baseline writes no run: it rewrites the
// benchcap row of every key of -name that has benchrun rows, from rows loaded with acr
// (each CI capture prints its row), and refuses a -name with no atfdb.benchenv row or
// with no key that has runs.
// acr -merge leaves every attribute a tuple leaves out, so the sniffer baselines and
// the comment stay.  x2bench.capture prints each test's old figures beside this run's,
// and x2bench.baseline the key's new baseline, so a re-baseline over a regression is
// seen.  A capture under a key with no atfdb.benchenv row adds one in the same merge,
// as a benchcap row needs it.
static void WriteBenchcap() {
    algo::cstring text;
    algo::cstring del;
    algo::cstring delopt;
    bool baseline = x2bench::_db.cmdline.mode == command_x2bench_mode_baseline;
    u32 nbase = 0;
    vrfy(!baseline || x2bench::ind_benchenv_Find(x2bench::_db.capname), tempstr() << "x2bench.baseline_nokey"
         << Keyval("name",x2bench::_db.capname)
         << Keyval("comment","no atfdb.benchenv row has this key; name a key that holds benchrun rows"));
    if (!x2bench::ind_benchenv_Find(x2bench::_db.capname)) {
        atfdb::Benchenv benchenv;
        benchenv.benchenv = x2bench::_db.capname;
        prlog("x2bench.capture_benchenv"
              <<Keyval("benchenv",benchenv.benchenv)
              <<Keyval("comment","the key has no atfdb.benchenv row; the capture adds one"));
        text << benchenv << eol;
    }
    tempstr runid(GetRunid());
    ind_beg(x2bench::_db_zd_active_benchtest_curs, test, x2bench::_db) if (!baseline) {
        tempstr key(BenchcapKey(test));
        atfdb::Benchrun run;
        run.benchrun  = tempstr() << key << "@" << runid;
        run.pub_mbsec = GetPassMedian(test, x2bench::GetPubMbSec);
        run.sub_mbsec = GetPassMedian(test, x2bench::GetSubMbSec);
        run.npass     = u32(x2bench::pass_run_N(test));
        run.cold      = PassColdQ(test);
        double lat_p50_us = GetPassMedian(test, GetLatP50);
        double lat_p99_us = GetPassMedian(test, GetLatP99);
        // a throughput key's new baseline follows in its x2bench.baseline line
        prlog("x2bench.capture"
              <<Keyval("benchcap",key)
              <<Keyval("run",runid)
              <<Keyval("npass",run.npass)
              <<Keyval("old_pub_mbsec",test.cap_pub_mbsec)
              <<Keyval("new_pub_mbsec",run.pub_mbsec)
              <<Keyval("old_sub_mbsec",test.cap_sub_mbsec)
              <<Keyval("new_sub_mbsec",run.sub_mbsec)
              <<Keyval("old_cold",test.cap_cold)
              <<Keyval("new_cold",run.cold)
              <<Keyval("old_lat_p50_us",test.cap_lat_p50_us)
              <<Keyval("new_lat_p50_us",lat_p50_us)
              <<Keyval("old_lat_p99_us",test.cap_lat_p99_us)
              <<Keyval("new_lat_p99_us",lat_p99_us));
        if (LatGateQ(test)) {
            text << "atfdb.benchcap" <<Keyval("benchcap",key)
                 <<Keyval("lat_p50_us",lat_p50_us) <<Keyval("lat_p99_us",lat_p99_us) << eol;
            WriteBenchcapopt(key, test.client_endpoint, test.client_opts, text, delopt);
        } else {
            prlog(run);
            // the benchcap row goes first: the run row refers to it
            tempstr runtext;
            runtext << run << eol;
            vrfy(x2bench::benchrun_InsertMaybe(run), tempstr() << "x2bench.dup_run" << Keyval("benchrun",run.benchrun));
            (void)WriteBaseline(key, test.client_endpoint, test.client_opts, text, del, delopt);
            text << runtext;
        }
    }ind_end;
    ind_beg(x2bench::_db_benchcap_curs, cap, x2bench::_db) if (baseline && cap.p_benchenv && cap.p_benchenv->benchenv == x2bench::_db.capname) {
        bool match = x2bench::_db.cmdline.benchtest.expr == ""
            || (cap.p_benchtest && algo_lib::Regx_Match(x2bench::_db.cmdline.benchtest, cap.p_benchtest->benchtest));
        if (match) {
            CheckBenchcapopt(cap);
        }
        if (match && WriteBaseline(cap.benchcap, cap.client_endpoint, cap.client_opts, text, del, delopt) > 0) {
            nbase++;
        }
    }ind_end;
    vrfy(!baseline || nbase > 0, tempstr() << "x2bench.baseline_norun"
         << Keyval("name",x2bench::_db.capname)
         << Keyval("comment","no key of -name (and -benchtest) has benchrun rows; load the rows the captures printed with acr -insert"));
    tempstr path = tempstr() << "temp/x2bench/benchcap." << getpid() << ".ssim";
    algo::CreateDirRecurse("temp/x2bench");
    algo::StringToFile(text, path);
    command::acr acr;
    acr.in    = x2bench::_db.cmdline.in;
    acr.merge = true;
    acr.print = false;
    acr.write = true;
    command::bash_proc bash;
    bash.cmd.c << command::acr_ToCmdline(acr) << " < " << algo::strptr_ToBash(path);
    if (del != "") {
        command::acr acrdel;
        acrdel.in     = x2bench::_db.cmdline.in;
        acrdel.query  = tempstr() << "atfdb.benchrun:(" << del << ")";
        acrdel.del    = true;
        acrdel.write  = true;
        acrdel.print  = false;
        acrdel.report = false;
        bash.cmd.c << " && " << command::acr_ToCmdline(acrdel);
    }
    if (delopt != "") {
        command::acr acrdel;
        acrdel.in     = x2bench::_db.cmdline.in;
        acrdel.query  = tempstr() << "atfdb.benchcapopt:(" << delopt << ")";
        acrdel.del    = true;
        acrdel.write  = true;
        acrdel.print  = false;
        acrdel.report = false;
        bash.cmd.c << " && " << command::acr_ToCmdline(acrdel);
    }
    int status = lib_x2cli::ChildRun(bash);
    (void)algo::DeleteFile(path);
    vrfy(status == 0, tempstr() << "x2bench: the capture's acr write failed" << Keyval("status", algo::DescribeWaitStatus(status)));
}

// Return the median MB/s over TEST's passes on SIDE (atfdb.benchside): what its
// writers published for pub, and what its readers read for sub.
static double GetSideMbSec(x2bench::FBenchtest &test, algo::strptr side) {
    return GetPassMedian(test, side == x2bench::atfdb_benchside_sub ? x2bench::GetSubMbSec : x2bench::GetPubMbSec);
}

// The ratio gate: every atfdb.benchratio row whose two tests both ran divides
// the numerator's median MB/s by the denominator's on the row's side, prints the
// quotient as x2bench.ratio, and fails when it falls under minratio.  A
// denominator that measured nothing on that side gives no quotient, and the row
// fails as x2bench.ratio_unmeasured.  A minratio of 0 prints the quotient and
// sets no minimum; an unmeasured denominator still fails.  Returns false if any
// row failed.  An absolute floor compares
// MB/s against a number captured on one environment, and the same binary
// measures 443 MB/s for ci-zshm_ps4_1k on dc1-2 and 54 on dc1-5, so a real 7x
// slowdown looks like a slow machine.  A ratio of two tests measured in one run
// divides out the machine's speed.  Each pair is one publish shape with a stage
// removed, so ci-pub_cmt_128 over ci-pub_txn_128 is what committing costs; both
// only publish, so the row compares the pub side.  The quotient keeps the
// fabric's cost structure: a healthy build spans 0.28 to 1.26 across the
// captured environments, so minratio sits below the lowest healthy value.  It is
// a coarse bound for an order-of-magnitude differential regression (the build
// that measured 0.054) and leaves the tight bound to the absolute floor.  A
// slowdown of the whole system moves no ratio, so the two gates fail on
// different things.
static bool CheckRatio() {
    bool ret = true;
    ind_beg(x2bench::_db_benchratio_curs, ratio, x2bench::_db) {
        x2bench::FBenchtest *num = x2bench::ind_benchtest_Find(ratio.benchtest);
        x2bench::FBenchtest *den = x2bench::ind_benchtest_Find(ratio.denom);
        bool ran = num && den && zd_active_benchtest_InLlistQ(*num) && zd_active_benchtest_InLlistQ(*den);
        double den_mbsec = ran ? GetSideMbSec(*den, ratio.side) : 0;
        if (ran && den_mbsec <= 0) {
            ret = false;
            prerr("x2bench.ratio_unmeasured"
                  <<Keyval("test",ratio.benchtest)
                  <<Keyval("denom",ratio.denom)
                  <<Keyval("side",ratio.side)
                  <<Keyval("denom_mbsec",den_mbsec)
                  <<Keyval("comment","the denominator measured nothing on this side; name a side both tests measure (atfdb.benchratio side)"));
        } else if (ran) {
            double num_mbsec = GetSideMbSec(*num, ratio.side);
            double got = num_mbsec / den_mbsec;
            bool pass = got >= ratio.minratio;
            ret = ret && pass;
            prlog("x2bench.ratio"
                  <<Keyval("test",ratio.benchtest)
                  <<Keyval("denom",ratio.denom)
                  <<Keyval("side",ratio.side)
                  <<Keyval("test_mbsec",num_mbsec)
                  <<Keyval("denom_mbsec",den_mbsec)
                  <<Keyval("ratio",got)
                  <<Keyval("minratio",ratio.minratio)
                  <<Keyval("success",pass ? "Y" : "N"));
        }
    }ind_end;
    return ret;
}

// Print the table over the queued tests: per test, the median over its passes of
// what its writers published (PUB) and its readers read (SUB) in MB/s and
// messages a second, and of the p50 and p99 of its live readers' latency in usec,
// and whether the txn caches were cold on every pass.
// -mode:cmp adds each side's floor (GetFloor: the row's floor fraction of the -name env's captured
// figure) and a RESULT column; -mode:list shows the captured baselines and floors;
// -mode:capture re-baselines both figures.  A test is gated on throughput or
// latency as its benchtest's gate says (GatePassQ).  Publish and read are floored
// separately, because a stream read by four consumers delivers each record four
// times; a cap of 0 leaves that side ungated, as for a test with no readers.
// Latency is a ceiling on p50 at -cmplat times the captured figure, and on p99
// at -cmplat99 times its captured figure.  A cmp also fails a throughput reading taken warm (cold:N), since a warm
// number passes a cold floor by what the cache held.  The COLD column shows the
// regime.  Returns false if any test fell below a floor, rose above a latency
// ceiling or read warm (cmp mode only).
static bool PrintResults() {
    bool listmode = x2bench::_db.cmdline.mode == command_x2bench_mode_list;
    bool cmpmode  = x2bench::_db.cmdline.mode == command_x2bench_mode_cmp;
    bool floors   = listmode || cmpmode;
    algo_lib::FTxttbl tbl;
    AddRow(tbl);
    AddCols(tbl, floors ? "BENCHCAP,MSGSIZE,NPUB,NSUB,FANIN,FANOUT,PUBMB/S,PUBMSG/S,PUBFLOOR,SUBMB/S,SUBMSG/S,SUBFLOOR,P50US,P50CEIL,P99US,P99CEIL,COLD"
            : "BENCHCAP,MSGSIZE,NPUB,NSUB,FANIN,FANOUT,PUBMB/S,PUBMSG/S,SUBMB/S,SUBMSG/S,P50US,P99US,COLD");
    if (cmpmode) {
        AddCols(tbl, "RESULT");
    }
    bool allpass = true;
    ind_beg(x2bench::_db_zd_active_benchtest_curs, test, x2bench::_db) {
        double subfloor = GetFloor(test, test.cap_sub_mbsec, test.cap_sub_thresh);
        double pubfloor = GetFloor(test, test.cap_pub_mbsec, test.cap_pub_thresh);
        u64 msgsize     = algo::ParseSize(test.msgsize);
        double submbsec = listmode ? test.cap_sub_mbsec : GetPassMedian(test, x2bench::GetSubMbSec);
        double pubmbsec = listmode ? test.cap_pub_mbsec : GetPassMedian(test, x2bench::GetPubMbSec);
        double submsgsec = listmode ? (msgsize > 0 ? submbsec * 1e6 / msgsize : 0) : GetPassMedian(test, x2bench::GetSubMsgSec);
        double pubmsgsec = listmode ? (msgsize > 0 ? pubmbsec * 1e6 / msgsize : 0) : GetPassMedian(test, x2bench::GetPubMsgSec);
        bool cold    = listmode ? test.cap_cold : PassColdQ(test);
        double p50us   = listmode ? test.cap_lat_p50_us : GetPassMedian(test, GetLatP50);
        double p99us   = listmode ? test.cap_lat_p99_us : GetPassMedian(test, GetLatP99);
        double p50ceil = GetCeilP50(test);
        double p99ceil = GetCeilP99(test);
        bool pass = !cmpmode || (GatePassQ(test) && (cold || LatGateQ(test)));
        allpass = allpass && pass;
        AddRow(tbl);
        tempstr benchcap_key;
        if (x2bench::_db.capname != "") {
            benchcap_key = BenchcapKey(test);
        } else {
            benchcap_key = test.benchtest;
        }
        AddCol(tbl, benchcap_key);
        AddCol(tbl, test.msgsize,                   algo_TextJust_j_right);
        AddCol(tbl, tempstr() << test.npub,         algo_TextJust_j_right);
        AddCol(tbl, tempstr() << test.nsub,         algo_TextJust_j_right);
        AddCol(tbl, tempstr() << test.fanin,        algo_TextJust_j_right);
        AddCol(tbl, tempstr() << test.fanout,       algo_TextJust_j_right);
        AddCol(tbl, tempstr() << i64(pubmbsec),     algo_TextJust_j_right);
        AddCol(tbl, tempstr() << i64(pubmsgsec),    algo_TextJust_j_right);
        if (floors) {
            AddCol(tbl, tempstr() << i64(pubfloor), algo_TextJust_j_right);
        }
        AddCol(tbl, tempstr() << i64(submbsec),     algo_TextJust_j_right);
        AddCol(tbl, tempstr() << i64(submsgsec),    algo_TextJust_j_right);
        if (floors) {
            AddCol(tbl, tempstr() << i64(subfloor), algo_TextJust_j_right);
        }
        AddCol(tbl, tempstr() << i64(p50us + 0.5),       algo_TextJust_j_right);
        if (floors) {
            AddCol(tbl, tempstr() << i64(p50ceil + 0.5), algo_TextJust_j_right);
        }
        AddCol(tbl, tempstr() << i64(p99us + 0.5),       algo_TextJust_j_right);
        if (floors) {
            AddCol(tbl, tempstr() << i64(p99ceil + 0.5), algo_TextJust_j_right);
        }
        AddCol(tbl, cold ? strptr("Y") : strptr("N"));
        if (cmpmode) {
            AddCol(tbl, pass ? strptr("PASS") : strptr("FAIL"));
        }
    }ind_end;
    prlog((listmode ? "x2bench: tests:" : "x2bench: test results:") << "\n" << tbl);
    // a listed test is one to choose, so each line that runs it alone names its test
    // after the shell's comment mark and pastes as it stands
    if (listmode) {
        ind_beg(x2bench::_db_zd_active_benchtest_curs, test, x2bench::_db) {
            prlog(x2bench::ReproCmdline(test) << "  # " << test.benchtest);
        }ind_end;
    }
    // Per-test result line after the table, cmp mode only.  Every pass runs to the end
    // and the medians are judged here; gli -list:trace filters success:N.
    if (cmpmode) {
        ind_beg(x2bench::_db_zd_active_benchtest_curs, test, x2bench::_db) {
            prlog("x2bench.result"
                  <<Keyval("test",test.benchtest)
                  <<Keyval("gate",test.gate)
                  <<Keyval("npass",x2bench::pass_run_N(test))
                  <<Keyval("cold",PassColdQ(test))
                  <<Keyval("cap_cold",test.cap_cold)
                  <<Keyval("sub_mbsec",i64(GetPassMedian(test, x2bench::GetSubMbSec)))
                  <<Keyval("cap_sub_mbsec",i64(test.cap_sub_mbsec))
                  <<Keyval("sub_floor",i64(GetFloor(test, test.cap_sub_mbsec, test.cap_sub_thresh)))
                  <<Keyval("pub_mbsec",i64(GetPassMedian(test, x2bench::GetPubMbSec)))
                  <<Keyval("cap_pub_mbsec",i64(test.cap_pub_mbsec))
                  <<Keyval("pub_floor",i64(GetFloor(test, test.cap_pub_mbsec, test.cap_pub_thresh)))
                  <<Keyval("lat_nmsg",i64(GetPassMedian(test, GetLatNmsg)))
                  <<Keyval("lat_p50_usec",GetPassMedian(test, GetLatP50))
                  <<Keyval("lat_p50_ceil",GetCeilP50(test))
                  <<Keyval("lat_p99_usec",GetPassMedian(test, GetLatP99))
                  <<Keyval("lat_p99_ceil",GetCeilP99(test))
                  <<Keyval("success",GatePassQ(test) ? "Y" : "N"));
        }ind_end;
    }
    if (cmpmode) {
        allpass = CheckRatio() && allpass;
    }
    if (x2bench::_db.cmdline.mode == command_x2bench_mode_capture && x2bench::_db.capname != "") {
        WriteBenchcap();
        prlog("x2bench: captured to benchcap.ssim"<<Keyval("name",x2bench::_db.capname));
    }
    return allpass;
}

// The queue is empty: print the results table, stop the worker pool, and exit
// MainLoop once every worker has departed (PoolStopWait), so the run ends no later
// than its workers and a cluster stop that follows meets none of them.  A test that
// failed its gate exits non-zero (the CI gate).  Called from
// NextTest when it exhausts the queue.  The exit holds until every verb in flight
// has ended (zd_verb; In_GUEndRequestMsg re-enters here), because exiting during a
// failed pass's counter dump would drop its one diagnostic.  The failure is an
// exit code and an error line, not a thrown exception: a held exit runs inside a
// message handler, and an exception cannot cross the generated dispatch (an
// unoptimized build ends in std::terminate, exit 134, where the gate means exit 1).
void x2bench::MaybeQuit() {
    if (x2bench::_db.quit_pending && x2bench::zd_verb_N() == 0) {
        x2bench::_db.quit_pending = false;
        bool allpass = PrintResults();
        if (!allpass) {
            prerr("x2bench.gate_fail"
                  <<Keyval("comment","a test's median over the passes fell below its floor (benchcap mbsec * pub_thresh or sub_thresh, or * cmpthresh where 0) or its ratio (benchratio minratio),"
                           " rose above a latency ceiling (benchcap lat_p50_us * cmplat, lat_p99_us * cmplat99), or read warm (cold:N) on a throughput test, or a ratio had no denominator;"
                           " the x2bench.result, x2bench.ratio and x2bench.ratio_unmeasured lines above name it"));
            algo_lib::_db.exit_code = 1;
        }
        x2bench::PoolStopWait(x2bench_Poolstate_end);
    }
}

// Start the benchtest at the head of cd_benchtest_start, once the worker pool is
// ready (pool_state; KickTest respawns the pool when it lacks a class the test
// wants, PoolCoversQ) and every verb the test began with (the cache clear and
// probe) has ended (zd_verb; VerbDone).  This is the one site that loads a test's
// volume into the cmdline, prints the benchtest record, and reconciles participants
// (AssignWork).  Timing for batch 0 starts once every participant reports ready
// (MaybeStartBatch), so reconcile latency is excluded.
void x2bench::cd_benchtest_start_Step() {
    x2bench::FBenchtest *test = cd_benchtest_start_First();
    if (test && x2bench::_db.pool_state == x2bench_Poolstate_ready && x2bench::zd_verb_N() == 0) {
        cd_benchtest_start_RemoveFirst();
        command::x2bench &cmd = x2bench::_db.cmdline;
        cmd.nmsg     = test->nmsg;
        cmd.msg_size = test->msgsize;

        // Per-batch message budget (AssignWork divides it across the participants).  The
        // batch count is the benchtest's nbatch; -nrep is the group-repeat count.
        u64 nmsg_total = algo::ParseSize(cmd.nmsg);
        u32 n_batches  = test->nbatch > 0 ? test->nbatch : 1;
        x2bench::_db.batch_msgs = nmsg_total / n_batches;

        // the largest reader batch offset in the pipeline extends the batch count by that
        // many drain batches
        x2bench::_db.max_offset = 0;
        ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
            x2bench::_db.max_offset = u32_Max(x2bench::_db.max_offset, stage.offset);
        }ind_end;

        // At a fixed offered rate MB/s echoes the pace, so it must never become a captured
        // baseline or cmp floor.  A latency test is paced on purpose and gates no MB/s
        // (LatGateQ).  Each group's rate comes from the flow that paces it (Main_Stream).
        if (!LatGateQ(*test) && (cmd.mode == command_x2bench_mode_capture || cmd.mode == command_x2bench_mode_cmp)) {
            ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
                double rate = double(algo::ParseSize(stage.rate));
                vrfy(rate <= 0, tempstr()<<"x2bench: -mode:capture/cmp refuses a paced throughput benchtest, whose MB/s echoes its pace; a paced test gates latency (gate:latency)"
                     <<Keyval("benchtest",test->benchtest));
            }ind_end;
        }

        test->run.name     = test->benchtest;
        // Show the whole test record: copy the FBenchtest back into an atfdb.benchtest
        // record, print it on one line, then each flow beneath.
        atfdb::Benchtest catrow;
        x2bench::benchtest_CopyOut(*test, catrow);
        prlog("--------------------------------------------------------------------");
        prlog(x2bench::ReproCmdline(*test));
        prlog(catrow);
        ind_beg(x2bench::benchtest_c_benchflow_curs, flow, *test) {
            atfdb::Benchflow flowrow;
            x2bench::benchflow_CopyOut(flow, flowrow);
            prlog(flowrow);
        }ind_end;
        // The catalog row says what the test is; this says what its flows resolved to.  A
        // dashboard needs the pool size, and resolving the flows twice could disagree.
        report::x2bench_test test_report;
        test_report.name    = test->benchtest;
        test_report.npub    = test->npub;
        test_report.nsub    = test->nsub;
        test_report.nworker = test->nworker;
        x2bench::BusReportLine(tempstr() << x2bench::_db.cmdline.wname << " " << test_report);

        x2bench::AssignWork();
        x2bench::_db.batch_pending = true;
        x2bench::ArmReadyDeadline();
        x2bench::MaybeStartBatch();
    }
}

// Return the comment line that runs TEST alone from the command line, as
// `# x2bench -flow:... -nmsg:...`: TEST's flows in order, its message count, size,
// batch count, protocol, client endpoint and client options, and this run's options that
// change what a test does (the input, the command stream, the acklevel, the publishing
// bounds, the cut, local workers and the principal).  Options that pick tests, drive a session or compare against
// a baseline are left out, and so is a token, which the line never prints.
tempstr x2bench::ReproCmdline(x2bench::FBenchtest &test) {
    command::x2bench &cmdline = x2bench::_db.cmdline;
    command::x2bench repro;
    repro.in           = cmdline.in;
    repro.cmd_stream   = cmdline.cmd_stream;
    repro.acklevel     = cmdline.acklevel;
    repro.backpressure = cmdline.backpressure;
    repro.cut          = cmdline.cut;
    repro.local        = cmdline.local;
    repro.user         = cmdline.user;
    repro.r            = cmdline.r;
    repro.nmsg         = test.nmsg;
    repro.msg_size     = test.msgsize;
    repro.nbatch       = test.nbatch;
    repro.netproto     = test.netproto;
    repro.client_endpoint = test.client_endpoint;
    repro.client_opts  = test.client_opts;
    for (u32 idx = 1; idx <= u32(x2bench::c_benchflow_N(test)); idx++) {
        x2bench::FBenchflow *flow = x2bench::FindFlow(test, idx);
        if (flow) {
            command::flow_Alloc(repro) = x2bench::FlowArg(*flow);
        }
    }
    tempstr ret;
    ret << "# x2bench";
    command::x2bench_PrintArgv(repro, ret);
    return ret;
}

// Send CMDLINE on the bus connection for PURPOSE, on behalf of TEST (NULL for a
// verb no test owns), and hold it in flight until its end-of-request arrives:
// VerbOutput reads its answers and VerbDone acts on them.  A kick and the exit wait
// for the in-flight list to empty (zd_verb).
x2bench::FVerb &x2bench::SendVerb(x2bench::Purpose purpose, algo::strptr cmdline, x2bench::FBenchtest *test) {
    x2bench::FVerb &verb = verb_Alloc();
    verb.purpose     = purpose;
    verb.p_benchtest = test;
    verb.request_id  = x2bench::SendCmd(cmdline);
    vrfy_(verb_XrefMaybe(verb));
    return verb;
}

// One line of VERB's output, from PROC_ID under LOGCAT, read for what the verb was
// sent for.  A clear is answered by each txn's x2txn.evict line; a probe by each
// txn's x2rest.Txn row, whose largest cache_max decides a refill premise; a diag
// dump's lines print as x2bench.diag, to land in a CI log.  A leg answering on
// stderr marks the verb refused, or timed out when the line is the gateway's
// "timed out:"; a node recorded down answers as a refusal.
void x2bench::VerbOutput(x2bench::FVerb &verb, ams::ProcId proc_id, algo::strptr logcat, algo::strptr line) {
    bool stderrq = logcat == "stderr";
    bool timeoutq = stderrq && lib_x2prot::CmdTimedOutQ(line);
    verb.timedout = verb.timedout || timeoutq;
    verb.refused  = verb.refused || (stderrq && !timeoutq);
    if (verb.purpose == x2bench_Purpose_clear) {
        verb.answered = verb.answered || algo::StartsWithQ(line, "x2txn.evict");
    } else if (verb.purpose == x2bench_Purpose_probe) {
        x2rest::Txn row;
        if (x2rest::Txn_ReadStrptrMaybe(row, line)) {
            verb.answered  = true;
            verb.cache_max = u64_Max(verb.cache_max, row.cache_max);
        }
    } else if (verb.purpose == x2bench_Purpose_diag && !stderrq) {
        prlog("x2bench.diag"<<Keyval("from",proc_id)<<Keyval("text",line));
    }
}

// VERB's end-of-request arrived: act on what its answers said, then forget it.  A
// clear leaves the reading cold when a txn emptied its cache and no leg refused.  A
// refusal is the principal lacking w on /sys/cap/cache; the test runs anyway
// against whatever the tests before left warm, and the reading says so, so a cmp
// fails it and a capture records it.  A probe leaves the cache the test is
// measured against on the reading and says when it is not the one the test asked
// for.  Both assert and neither enforces, since an instrument that reconfigured
// what it measures could not be read as evidence about either.
void x2bench::VerbDone(x2bench::FVerb &verb) {
    x2bench::FBenchtest *test = verb.p_benchtest;
    if (verb.purpose == x2bench_Purpose_clear && test) {
        bool cold = verb.answered && !verb.refused && !verb.timedout;
        test->run.cold = cold;
        algo::strptr comment = cold ? "every receive cache emptied"
            : verb.refused  ? "clear refused (the principal needs w on /sys/cap/cache, or a node is recorded down); measuring against a warm cache"
            : verb.timedout ? "clear not answered within the command deadline (credentials are not the cause); measuring against a warm cache"
            : "clear unanswered; measuring against a warm cache";
        prlog("x2bench.rxcache_clear"<<Keyval("benchtest",test->benchtest)
              <<Keyval("cold",cold)
              <<Keyval("comment", comment));
    } else if (verb.purpose == x2bench_Purpose_probe && test) {
        u32 need_mb = test->c_benchtopo ? test->c_benchtopo->rxcachemb : 0;
        u32 have_mb = u32(verb.cache_max / 1000000);
        bool satisfied = have_mb > 0 && have_mb <= need_mb;
        test->run.rxcachemb = have_mb;
        prlog("x2bench.rxcache_probe"<<Keyval("benchtest",test->benchtest)
              <<Keyval("need_mb",need_mb)<<Keyval("have_mb",have_mb)<<Keyval("satisfied",satisfied));
        if (!satisfied) {
            prlog("x2bench.wrong_cluster"<<Keyval("benchtest",test->benchtest)
                  <<Keyval("rxcachemb",need_mb)<<Keyval("have_mb",have_mb)
                  <<Keyval("comment","measuring anyway; this reads the cache, not the store"));
        }
    }
    verb_Delete(verb);
}

// Empty every txn cache in the cluster before TEST starts, so the reading begins
// cold; what earlier tests left would otherwise decide whether a read is served
// from memory or the store.  The verb goes out on the bus connection and every txn
// answers; the start step holds the kick until the answer is complete, and the
// outcome lands on the reading as run.cold (VerbDone).
static void ClearRxCache(x2bench::FBenchtest &test) {
    x2bench::SendVerb(x2bench_Purpose_clear, "txn -evict", &test);
}

// Make TEST's protocol, client endpoint and client options the run's: -netproto,
// -client_endpoint and -client_opts, which the roster, the workers, the stream setup and
// the checks of a test's flows read.  A benchtest row carries all three, and a run from
// the command line copies the flags into its synthesized test, so every test runs in its
// own protocol.  A native test spawns no client, so client options there are refused.  A
// client endpoint sends an otlp client past X2; a nats test creates its streams through
// the gateway, so an endpoint is refused there.
void x2bench::LoadProto(x2bench::FBenchtest &test) {
    x2bench::CheckNetproto(test.netproto);
    vrfy(test.netproto != dev_Netproto_netproto_x2 || test.client_opts == "", tempstr()
         <<"x2bench.client_opts_native"<<Keyval("benchtest",test.benchtest)
         <<Keyval("comment","a native test spawns no client; clear client_opts or name a facade netproto"));
    vrfy(test.netproto == dev_Netproto_netproto_otlp || test.client_endpoint == "", tempstr()
         <<"x2bench.client_endpoint_netproto"<<Keyval("benchtest",test.benchtest)<<Keyval("netproto",test.netproto)
         <<Keyval("comment","a client_endpoint applies to otlp tests only; clear it or select otlp tests"));
    x2bench::_db.cmdline.netproto = test.netproto;
    x2bench::_db.cmdline.client_endpoint = test.client_endpoint;
    x2bench::_db.cmdline.client_opts = test.client_opts;
}

// Queue TEST to start.  cur_benchtest is set here, the one site that designates
// the running test.  ProbeRxCache asks which cache each test runs against and
// VerbDone reports a mismatch, so a reading carries the state it was taken in.  The
// soak orchestrator also drops the nodes' page caches per repetition for soaktests
// that read from the store.
static void KickTest(x2bench::FBenchtest &test) {
    // every kick measures from zero: a first run and an -nrep pass
    test.run.dur_sec  = 0;
    test.run.pub_sec  = 0;
    test.run.sub_sec  = 0;
    test.run.sub_bytes = 0;
    test.run.sub_msgs  = 0;
    test.run.pub_bytes = 0;
    test.run.pub_msgs  = 0;
    test.run.n_reject = 0;
    test.run.n_ack = 0;
    test.run.pub_skew = 0;
    test.run.sub_skew = 0;
    test.run.pub_wait_spread = 0;
    test.run.lat_nmsg = 0;
    test.run.lat_p50_usec = 0;
    test.run.lat_p99_usec = 0;
    test.run.lat_p999_usec = 0;
    test.run.lat_max_usec = 0;
    test.run.lat_nneg = 0;
    x2bench::_db.cur_benchtest = &test;
    // The test's protocol and client settings are the run's from here on (LoadProto): the
    // roster, the workers and the benchcap key read them there.  A pool spawned with
    // others is respawned, since a worker takes them at spawn.
    bool newproto = x2bench::_db.cmdline.netproto != test.netproto
        || x2bench::_db.cmdline.client_endpoint != test.client_endpoint
        || x2bench::_db.cmdline.client_opts != test.client_opts;
    x2bench::LoadProto(test);
    // The streams exist before the pool is judged, because where a shm producer runs
    // follows where its stream is appended (StreamHomeLoad).
    x2bench::Main_Stream(test);   // expand + create this test's streams into cd_stream
    x2bench::SortStream();        // stable order for round-robin assignment
    // Respawn the pool when there is none yet, or when it lacks workers of a
    // placement class the test wants, on the nodes it wants them.
    x2bench::PlaceBuild();
    bool respawn = x2bench::_db.pool_state == x2bench_Poolstate_none
        || newproto || !x2bench::PoolCoversQ();
    if (respawn) {
        x2bench::_db.pool_attach = test.attach;
        x2bench::RebuildPool();
    }
    x2bench::cd_benchtest_start_Insert(test);
}

// Start TEST: a fresh run (queue start, queue advance) and an -nrep replay
// both begin here, and every start empties the txn caches first.
static void StartTest(x2bench::FBenchtest &test) {
    ProbeRxCache(test);
    ClearRxCache(test);
    KickTest(test);
}

// Return how many passes the run makes over its selected tests: -nrep, and at least
// three in capture mode, whose rows hold each figure's median over the passes
// (WriteBenchcap); cmp gates the same medians (GatePassQ).  One pass is one draw from a wide spread: three cold passes of
// lat-idle read p99 88, 242 and 1280 us.
static u32 GetNpass() {
    u32 nrep = u32_Max(x2bench::_db.cmdline.nrep, 1);
    return x2bench::_db.cmdline.mode == command_x2bench_mode_capture ? u32_Max(nrep, 3) : nrep;
}

// End the current test: stop the run when the cluster refused a publish, then go to the
// next test (NextTest).
void x2bench::FinishTest() {
    if (x2bench::FBenchtest *test = x2bench::_db.cur_benchtest) {
        // A refused publish ends the run here, where the reject count is final.  A reject
        // is answered in microseconds with no bytes to the store, so a refused test would
        // finish at a huge MB/s and clear its floor.  The message carries the cluster's
        // reason: a record over the payload allowance, a closed partition or no write rights.
        vrfy(test->run.n_reject == 0, tempstr()
             << "x2bench: the cluster refused publishes during this test, so its rate measures refusal"
             << Keyval("test", test->benchtest)
             << Keyval("n_reject", test->run.n_reject)
             << Keyval("sub_mb_sec", x2bench::GetSubMbSec(test->run)));
        x2bench::NextTest();
    }
}

// Finalize the current test: clear the per-test assignment so the next test
// reassigns cleanly, then advance cur_benchtest to the next test in
// zd_active_benchtest and start it, or end the run when there is none.
// zd_active_benchtest is the persistent run set that PrintResults reports, so
// advancing is a cursor step and not a pop.
void x2bench::NextTest() {
    if (x2bench::FBenchtest *test = x2bench::_db.cur_benchtest) {
        // Sentinel: no real batch has id u32(-1), so a stale worker report arriving in the
        // inter-test gap fails the batch_no freshness check and counts toward no batch.
        x2bench::_db.batch_no = u32(-1);
        ind_beg(x2bench::_db_zd_child_joined_curs, child, x2bench::_db) {
            child.reported    = false;
            child.ready       = false;
            child.wcmd        = "";
            child.stream_list = "";
            child.n_streams   = 0;
            child.rquota      = 0;
            child.wquota      = 0;
            x2bench::c_stream_RemoveAll(child);
            x2bench::c_istream_RemoveAll(child);
        }ind_end;
        // A cmp pass that misses its gate decides nothing (the median does), and prints the
        // cluster's delivery-path counters, cumulative since boot, as x2bench.diag lines.
        if (x2bench::_db.cmdline.mode == command_x2bench_mode_cmp && !GateRunQ(*test)) {
            tempstr diagcmd;
            diagcmd << "metric -ssim -name:" << algo::strptr_ToSsim("(%n_refill%|%n_hb_stale%|%n_stream_open%|%n_stream_close%|%n_fetch_timeout%|%n_evict_%|%n_partepoch_ignore%)");
            x2bench::SendVerb(x2bench_Purpose_diag, diagcmd, test);
        }
        // Progress line for a long run: this test's 1-based position in the run queue over
        // the queue total.
        int progress = 0;
        ind_beg(x2bench::_db_zd_active_benchtest_curs, bt, x2bench::_db) {
            progress++;
            if (&bt == test) {
                break;
            }
        }ind_end;
        x2bench::pass_run_Alloc(*test) = test->run;
        // The finished test's aggregate, wname-prefixed like the worker reports, so a
        // cmd_stream observer sees each result as it lands.
        x2bench::BusReportLine(tempstr() << x2bench::_db.cmdline.wname << " " << test->run);
        prlog("x2bench.endtest"
              <<Keyval("progress", tempstr() << progress << "/" << x2bench::zd_active_benchtest_N())
              <<Keyval("benchcap", BenchcapKey(*test)));
        x2bench::FBenchtest *next = x2bench::zd_active_benchtest_Next(*test);
        if (next) {
            StartTest(*next);
        } else if (++x2bench::_db.pass_done < GetNpass()) {
            // The group finished a pass but -nrep is not reached: replay the selection.  Each
            // pass re-clears the cache (StartTest), so passes are independent measurements.
            prlog("x2bench.pass"<<Keyval("done", x2bench::_db.pass_done)<<Keyval("of", GetNpass()));
            StartTest(*x2bench::zd_active_benchtest_First());
        } else {
            x2bench::_db.quit_pending = true;
            x2bench::MaybeQuit();
        }
    }
}

// Pool barrier released (every worker hello'd, or a quorum at the deadline): the
// pool is attached and the pending test may start, since cd_benchtest_start_Step
// gates on pool_state.
void x2bench::PoolReady() {
    x2bench::_db.pool_state = x2bench_Poolstate_ready;
}

// The bus is up (cmd_stream subscribed from its live eof): kick the first queued
// test.  Its KickTest builds and spawns the first worker pool, startup being a
// teardown with no old pool to quit.
void x2bench::StartQueue() {
    if (x2bench::FBenchtest *first = x2bench::zd_active_benchtest_First()) {
        StartTest(*first);
    }
}

// -mode:list: print every benchtest matching -benchtest (all when neither
// -benchtest nor -flow is given) in the results-table format, with the -name env's
// captured mbsec in place of run results and beneath it the command line that runs
// each test alone.  With -flow, print the flows given on the command line, which
// checks a flow list without a cluster.  No cluster contact; nothing runs.
void x2bench::ListTest() {
    // With flows on the command line, list what they resolve to instead of the catalog.
    // Nothing reaches a cluster, so this checks endpoints, names and worker counts.
    if (x2bench::_db.cmdline.benchtest.expr == "" && command::flow_N(x2bench::_db.cmdline) == 0) {
        Regx_ReadSql(x2bench::_db.cmdline.benchtest, "%", true);
    }
    x2bench::ResolveCapname();
    x2bench::BuildQueue();
    PrintResults();
}

// Rewrite each benchcap row of -name from its benchrun rows (-mode:baseline), with no
// cluster: the rows of several CI captures, loaded with acr, make one baseline.  A key
// gated against another env's baselines (atfdb.benchbasis) is refused, as for a capture.
void x2bench::RunBaseline() {
    x2bench::ResolveCapname();
    vrfy(x2bench::_db.capname != "", "x2bench.baseline_noname  comment:\"-mode:baseline needs -name\"");
    WriteBenchcap();
}

// Build the test queue.  cmp mode queues one test per captured benchcap on this
// env; the other driver modes queue every matching benchtest; an empty -benchtest
// synthesizes a single test from the cmdline for a one-off run.  The synthesized
// test carries every cmdline field the run depends on, because
// cd_benchtest_start_Step reads nmsg and msg_size off the test record for every
// test; a field left uncopied reads back empty.  A rate and a shape travel on the
// flow.
void x2bench::BuildQueue() {
    bool cmpmode = x2bench::_db.cmdline.mode == command_x2bench_mode_cmp;
    // a benchtest row carries its own client settings, as it carries its protocol; the
    // flags would be overwritten by each row's, so they are refused beside -benchtest
    vrfy(x2bench::_db.cmdline.benchtest.expr == ""
         || (x2bench::_db.cmdline.client_endpoint == "" && x2bench::_db.cmdline.client_opts == ""), tempstr()
         <<"x2bench.client_benchtest"
         <<Keyval("comment","-client_endpoint and -client_opts set a command-line run; put them in a benchtest row instead"));
    if (x2bench::_db.cmdline.benchtest.expr == "") {
        x2bench::FBenchtest &f = x2bench::benchtest_Alloc();
        f.benchtest = "x2bench";
        // The topology is the -flow list, one value per hop, each a flow of this synthesized
        // test keyed by its own name (x2bench:1).  The default is one hop, five publishers
        // over a socket onto five streams.
        if (command::flow_N(x2bench::_db.cmdline) == 0) {
            x2bench::ParseFlowArg(f, 1, "5,/public/bench:5");
        } else {
            u32 idx = 0;
            ind_beg(command::x2bench_flow_curs, arg, x2bench::_db.cmdline) {
                idx++;
                x2bench::ParseFlowArg(f, idx, arg);
            }ind_end;
        }
        f.nmsg      = x2bench::_db.cmdline.nmsg == "" ? strptr("1M") : strptr(x2bench::_db.cmdline.nmsg);
        // The synthesized test takes its batch count from -nbatch; -nrep is applied across
        // passes above.
        f.nbatch    = x2bench::_db.cmdline.nbatch;
        f.msgsize   = x2bench::_db.cmdline.msg_size;
        f.netproto   = x2bench::_db.cmdline.netproto;
        f.client_endpoint = x2bench::_db.cmdline.client_endpoint;
        f.client_opts = x2bench::_db.cmdline.client_opts;
        x2bench::zd_active_benchtest_Insert(f);
    } else if (cmpmode) {
        QueueBenchcaps();
    } else {
        QueueBenchtests();
    }
    LoadBenchcaps();
    // An explicit -nmsg overrides each selected test's catalog count; run and capture
    // otherwise measure the full catalog volume.
    if (x2bench::_db.cmdline.nmsg != "" && x2bench::_db.cmdline.benchtest.expr != "") {
        ind_beg(x2bench::_db_zd_active_benchtest_curs, test, x2bench::_db) {
            prlog("x2bench.nmsg_override"
                  <<Keyval("test",test.benchtest)
                  <<Keyval("catalog_nmsg",test.nmsg)
                  <<Keyval("nmsg",x2bench::_db.cmdline.nmsg));
            test.nmsg = x2bench::_db.cmdline.nmsg;
        }ind_end;
    }
    if (cmpmode) {
        // the queued tests carry their floor (cap_mbsec); -cmptime shrinks each one's nmsg
        // so a long capture still compares quickly
        CapForCmptime();
        // A cmp with nothing queued compared nothing and would exit 0, so an empty queue
        // fails, naming the environment and the capture that fills it.
        vrfy(!x2bench::zd_active_benchtest_EmptyQ(), tempstr()
             <<"x2bench.cmp_nobaseline"
             <<Keyval("name",x2bench::_db.capname)
             <<Keyval("comment",tempstr()<<"no benchcap baselines for this environment; capture first: "
                      <<"x2bench -name:"<<x2bench::_db.capname<<" -mode:capture -benchtest:<regx>"));
    }
    // Derive each queued test's plan (npub/fanin/nsub/fanout) and placement classes
    // from its flows, so RunOrchestrator can size the pool and KickTest respawn it.
    ind_beg(x2bench::_db_zd_active_benchtest_curs, test, x2bench::_db) {
        x2bench::LoadProto(test);
        x2bench::DeriveTopo(test);
        // Pool attachment: shm when any proc group is shm, else tcp.  The two mix in one
        // pipeline, each group placed by its own class.
        test.attach = x2::Attach(x2_Attach_sock);
        ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
            if (stage.attach == x2_Attach_shm) {
                test.attach = x2::Attach(x2_Attach_shm);
            }
        }ind_end;
    }ind_end;
}
