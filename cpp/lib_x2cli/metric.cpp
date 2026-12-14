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
// Target: lib_x2cli (lib) -- Client library for connecting to X2
// Exceptions: yes
// Source: cpp/lib_x2cli/metric.cpp
//
// The app's metrics, published through its session at the control gateway.  A
// client across the network has no ring to its node's monitor, so it hands its
// metrics to the gateway, which publishes them as its own (UGDefMetricMsg,
// UGPubMetricMsg, UGUndefMetricMsg).  The library keeps the table -- each
// metric's definition and its latest value -- because the gateway's copy ends
// with the session: every login of the main connection restates the table on
// the new session, and the gateway's metric goes on under the same name.
//
// A metric's definition goes out under a request id of its own range, which the
// library's other request ids never reach: the library's count from 1 << 40, and a
// metric's index added to 2 << 40.  So an id in the range names a metric
// definition, live or retired (the one id above every index, 1 << 39 past the
// base, is the settle request's, which no error answers), and a refusal still in flight when the app
// retires the metric is told apart from an error of the app's own, with no row
// kept for the retired metric.
//
// A metric's index is the session's handle for it.  It comes from a counter
// that only grows, so an index that retired is never given to another metric,
// and an update still in flight can never land on the wrong one.  Values are
// coalesced: a value set several times between two passes goes out once.

#include "include/algo.h"
#include "include/lib_x2cli.h"

// Return the request id the settle request goes out under: in the range of the metric ids, far
// above any metric's index, so no metric holds it.
static x2::RequestId MetricSettleId() {
    return x2::RequestId(lib_ams::_db.proc_id, (u64(2) << 40) + (u64(1) << 39));
}

// Send the settle request the app asked for (MetricSettleAsk) on the main connection, once
// its session holds the table and nothing is owed any more, so the request goes out behind
// every definition and value.  An empty list runs no step, so the callers that may find the
// list already empty call this too: the ask, the login that restates the table, and the
// retirement of the last metric the list owed (MetricUndef).
static void MetricSettleSend() {
    lib_x2cli::FConn *conn = lib_x2cli::MainConn();
    if (conn && conn->metric && lib_x2cli::_db.metric_settle_owed && !lib_x2cli::_db.metric_settle_out && lib_x2cli::zd_metric_send_EmptyQ()) {
        algo::ByteAry buf;
        lib_x2cli::UGEndRequestMsg_FmtByteAry(buf, MetricSettleId(), algo::strptr());
        lib_x2cli::SendMsg(*conn, ary_Getary(buf));
        lib_x2cli::_db.metric_settle_out = true;
    }
}

// Bring the main loop forward to its next pass, which sends what the metric
// list owes: the list's step runs before the timehook step, so a metric set
// from a timer would otherwise wait for the loop's next wake.
static void MetricWake() {
    algo_lib::_db.next_loop = algo_lib::_db.clock;
}

// Define the metric NAME, of TYPE in UNIT, which the app publishes through its
// session, and return it; a NAME already defined returns the metric it names.
// NAME is <client>.<name>, and the gateway keeps it under the head client. and the
// session's principal as client.<principal>.<client>.<name>, a '.' in the principal
// reading %2E.  LABEL is the metric's label
// tuple, printed: its head is the Prometheus family and each attribute a
// label, and empty leaves the metric off the /metrics page.
//
// The call records the metric and returns.  The definition is owed to the
// main connection from here on, and goes out on it once that connection has logged
// in.  A gateway that refuses it answers a GUErrorMsg under the metric's
// request_id, which reaches the app through h_msg.  The refusal ends neither
// the client nor its checkpoint, whatever the error policy, since a metric is
// auxiliary and the gateway restates the same refusal on each login.
// A refusal that arrives after the app retired the metric is the same refusal.
lib_x2cli::FMetric &lib_x2cli::MetricDef(algo::strptr name, x2_MetricTypeEnum type, x2_UnitEnum unit, algo::strptr label DFLTVAL("")) {
    lib_x2cli::FMetric *metric = lib_x2cli::ind_metric_Find(name);
    if (!metric) {
        metric = &lib_x2cli::metric_Alloc();
        metric->metric = name;
        metric->metric_index = lib_x2cli::_db.metric_index_top++;
        metric->request_id = x2::RequestId(lib_ams::_db.proc_id, (u64(2) << 40) + metric->metric_index);
        metric->type = type;
        metric->unit = unit;
        metric->label = label;
        vrfy(lib_x2cli::metric_XrefMaybe(*metric), algo_lib::_db.errtext);
        MetricWake();
    }
    return *metric;
}

// Set METRIC to VALUE with N updates in all, and owe the new value to the main
// connection, when either differs from what METRIC holds.  A value set again
// before the next pass replaces the one owed.
void lib_x2cli::MetricSetN(lib_x2cli::FMetric &metric, u64 value, u64 n) {
    if (value != metric.vlast || n != metric.n) {
        metric.vlast = value;
        metric.n = n;
        lib_x2cli::zd_metric_send_Insert(metric);
        MetricWake();
    }
}

// Set METRIC to VALUE, counting one update, when VALUE differs from the value
// METRIC holds, since a reader learns only from a change.
void lib_x2cli::MetricSet(lib_x2cli::FMetric &metric, u64 value) {
    if (value != metric.vlast) {
        lib_x2cli::MetricSetN(metric, value, metric.n + 1);
    }
}

// Return whether REQUEST_ID is in the range of the ids a metric's definition goes
// out under, so a GUErrorMsg under it is a refused metric definition.  The range
// holds the id of a live metric and of one the app retired, whose refusal can
// still be in flight, and no row stands for either.
bool lib_x2cli::MetricReqQ(x2::RequestId request_id) {
    return request_id.value >= (u64(2) << 40) && request_id.value < (u64(3) << 40);
}

// Retire METRIC and forget it.  When the main connection's session holds its
// definition, the retirement goes out on it now; otherwise no session holds the
// metric, and the row alone goes.  A refusal of the definition that is still in
// flight comes back under the id the definition went out under, which
// MetricReqQ still tells from an error of the app's own.
void lib_x2cli::MetricUndef(lib_x2cli::FMetric &metric) {
    lib_x2cli::FConn *conn = lib_x2cli::MainConn();
    if (conn && conn->metric && metric.def_sent) {
        algo::ByteAry buf;
        lib_x2cli::UGUndefMetricMsg_FmtByteAry(buf, metric.metric_index);
        lib_x2cli::SendMsg(*conn, ary_Getary(buf));
    }
    lib_x2cli::metric_Delete(metric);
    // the row may have been the last the list owed, and an empty list runs no step
    MetricSettleSend();
}

// Owe the whole metric table to CONN, the main connection, which has just
// logged in on a session that holds none of it.  Every definition and every
// value goes out again on the next pass, in the order the app defined the metrics, so
// the gateway's metrics resume where the last session left them, and a gateway that
// refuses the metrics past its bound refuses the same ones on each login.
void lib_x2cli::MetricRestate(lib_x2cli::FConn &conn) {
    // what was owed to the session that is gone is owed again, in definition order and no other
    lib_x2cli::zd_metric_send_RemoveAll();
    ind_beg(lib_x2cli::_db_zd_metric_curs, metric, lib_x2cli::_db) {
        metric.def_sent = false;
        lib_x2cli::zd_metric_send_Insert(metric);
    }ind_end;
    // an answer to the settle request came on the session that is gone; ask again on this one
    lib_x2cli::_db.metric_settle_out = false;
    lib_x2cli::_db.metric_settle_done = false;
    lib_x2cli::_db.metric_settle_again = false;
    conn.metric = true;
    MetricSettleSend();
    MetricWake();
}

// Send the main connection what it is owed: each metric's definition, when its
// session does not hold it yet, and then the metric's value, when it has one.
// While the main connection is down, or has not been sent the table yet, the
// list waits, and the step leaves the loop to sleep; the login that brings the
// connection back restates the table (MetricRestate).  A settle request the app made
// (MetricSettleAsk) goes out behind everything the list owed.
// Each definition that goes out is told under -verbose as lib_x2cli.metric_def_out,
// so a test that must act after the gateway has the definition can wait for it.
void lib_x2cli::zd_metric_send_Step() {
    lib_x2cli::FConn *conn = lib_x2cli::MainConn();
    if (conn && conn->metric) {
        algo::ByteAry buf;
        while (lib_x2cli::FMetric *metric = lib_x2cli::zd_metric_send_RemoveFirst()) {
            if (!metric->def_sent) {
                lib_x2cli::UGDefMetricMsg_FmtByteAry(buf, metric->request_id, metric->metric_index, metric->type, metric->unit, metric->metric, metric->label);
                lib_x2cli::SendMsg(*conn, ary_Getary(buf));
                metric->def_sent = true;
                verblog("lib_x2cli.metric_def_out" << Keyval("metric", metric->metric) << Keyval("request_id", metric->request_id.value));
            }
            if (metric->n > 0) {
                lib_x2cli::UGPubMetricMsg_FmtByteAry(buf, metric->metric_index, metric->vlast, metric->n);
                lib_x2cli::SendMsg(*conn, ary_Getary(buf));
            }
        }
    }
    MetricSettleSend();
}

// Ask to hear that the gateway has handled every definition, value and retirement the app
// sent so far.  The request goes out behind them on the main connection once its session
// holds the table, and the gateway's answer, the end of that request, reaches the app through
// h_msg; MetricSettledQ then answers true.  A refusal of a definition comes back before the
// answer, since the gateway handles the messages of one connection in order.  An app that
// ends right after its last set (x2write -payload:metric) waits for this, or it would end
// with definitions unsent and refusals unheard.  Each ask covers what the app sent before
// it: an ask after an answer starts a new settle, and an ask while the request is in
// flight has another request follow its answer (MetricEnd).
void lib_x2cli::MetricSettleAsk() {
    bool inflight = lib_x2cli::_db.metric_settle_out && !lib_x2cli::_db.metric_settle_done;
    lib_x2cli::_db.metric_settle_owed = true;
    lib_x2cli::_db.metric_settle_out = inflight;
    lib_x2cli::_db.metric_settle_done = false;
    lib_x2cli::_db.metric_settle_again = inflight;
    MetricSettleSend();
    MetricWake();
}

// Return whether the app asked to settle (MetricSettleAsk), the table is sent, and the gateway
// answered the request.
bool lib_x2cli::MetricSettledQ() {
    return lib_x2cli::_db.metric_settle_owed && lib_x2cli::_db.metric_settle_done && lib_x2cli::zd_metric_send_EmptyQ();
}

// The end of request MSG.  The answer to the settle request completes the settle when it
// comes on the main connection, unless the app asked again while it was in flight: then
// another request goes out, behind what the app sent since.  The app hears the end as
// every other end.  Return whether MSG answers the settle request.
bool lib_x2cli::MetricEnd(x2::GUEndRequestMsg &msg) {
    bool ret = msg.request_id == MetricSettleId() && lib_x2cli::_db.metric_settle_out;
    // an answer from a connection that is not the main one is the old session's, which a login
    // since has restated (MetricRestate)
    if (ret && lib_x2cli::_db.cur_conn == lib_x2cli::MainConn()) {
        bool again = lib_x2cli::_db.metric_settle_again;
        lib_x2cli::_db.metric_settle_done = !again;
        lib_x2cli::_db.metric_settle_out = !again;
        lib_x2cli::_db.metric_settle_again = false;
        MetricSettleSend();
    }
    return ret;
}
