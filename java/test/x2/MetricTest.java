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
// Target: jlib_x2cli (custom) -- The Java client of X2: the x2cli library, its loop, its tools and its tests
// Source: java/test/x2/MetricTest.java
//

package x2;

import gen.x2;
import port.lib_x2prot;
import x2.x2cli.X2cli;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

// The app's metrics of the x2cli library, driven by gateway frames: what goes out in
// which order, the restate on each login, the coalescing of values, the request ids
// of a definition and the refusal that comes back under one, and the settle.  The
// wire forms are the gateway's to check (atf_x2 metric.func, metric.error, metric.bound).
// Run it as java -cp <classes> x2.MetricTest; it exits 1 on a failure.
public final class MetricTest {
    private MetricTest() {
    }

    public static void main(String[] args) throws Exception {
        defineSetUndef();
        restate();
        refusal();
        settle();
        System.out.println(Check.nfail == 0 ? "PASS" : "FAILED " + Check.nfail);
        System.exit(Check.nfail == 0 ? 0 : 1);
    }

    // One metric message among the frames of a call, as text: def NAME, pub INDEX VALUE
    // N, undef INDEX, or end ID.
    static List<String> rows(AppmsgTest.Cli c) {
        List<String> ret = new ArrayList<>();
        for (byte[] f : c.frames()) {
            long typ = lib_x2prot.u32(f, 0);
            if (typ == x2.UGDefMetricMsg.TYPE) {
                x2.UGDefMetricMsg m = x2.UGDefMetricMsg.decode(f, 0, f.length);
                ret.add("def " + new String(m.metric_name, StandardCharsets.UTF_8) + " " + m.request_id.value + " " + m.request_id.proc_id.value);
            } else if (typ == x2.UGPubMetricMsg.TYPE) {
                x2.UGPubMetricMsg m = x2.UGPubMetricMsg.decode(f, 0, f.length);
                ret.add("pub " + m.metric_index + " " + m.vlast + " " + m.n);
            } else if (typ == x2.UGUndefMetricMsg.TYPE) {
                x2.UGUndefMetricMsg m = x2.UGUndefMetricMsg.decode(f, 0, f.length);
                ret.add("undef " + m.metric_index);
            } else if (typ == x2.UGEndRequestMsg.TYPE) {
                x2.UGEndRequestMsg m = x2.UGEndRequestMsg.decode(f, 0, f.length);
                ret.add("end " + m.request_id.value);
            }
        }
        return ret;
    }

    // Start C.
    static AppmsgTest.Cli started() {
        AppmsgTest.Cli c = new AppmsgTest.Cli();
        c.cli.start();
        c.take();
        return c;
    }

    // Define metrics before the login, set one three times, and log in, and check
    // what goes out and when: nothing before the login; then each definition in the
    // order the app defined it, a's followed by its one value, 3 with 3 updates; two
    // sets taken once go out once; a retirement goes out, and its index is not given
    // to the next metric.
    static void defineSetUndef() {
        AppmsgTest.Cli c = started();
        X2cli.Metric a = c.cli.metricDef("app.a", x2.MetricType.gauge, x2.Unit.count, "app_a");
        X2cli.Metric b = c.cli.metricDef("app.b", x2.MetricType.counter, x2.Unit.count, "");
        Check.ok(c.cli.metricDef("app.a", 0, 0, "") == a, "a second definition of a name returns the metric");
        c.cli.metricSet(a, 1);
        c.cli.metricSet(a, 2);
        c.cli.metricSet(a, 3);
        c.take();
        Check.ok(rows(c).isEmpty(), "no metric message goes out before the login");
        c.login();
        // the login's last call is the one that sent them
        Check.ok(rows(c).equals(List.of("def app.a " + X2cli.METRIC_ID_BASE + " " + AppmsgTest.PROC, "pub 0 3 3",
            "def app.b " + (X2cli.METRIC_ID_BASE + 1) + " " + AppmsgTest.PROC)), "the login sends the table in definition order: " + rows(c));
        Check.ok(X2cli.metricIdQ(a.requestId) && X2cli.metricIdQ(b.requestId) && !X2cli.metricIdQ(5), "the ids are in the metric range");
        c.cli.metricSet(a, 4);
        c.cli.metricSet(a, 5);
        c.take();
        Check.ok(rows(c).equals(List.of("pub 0 5 5")), "two sets go out once: " + rows(c));
        c.cli.metricUndef(b);
        c.take();
        Check.ok(rows(c).equals(List.of("undef 1")), "the retirement goes out: " + rows(c));
        X2cli.Metric d = c.cli.metricDef("app.d", x2.MetricType.gauge, x2.Unit.count, "");
        Check.ok(d.requestId == X2cli.METRIC_ID_BASE + 2, "a retired index is not given again");
    }

    // Lose the connection and log in again, and check that the whole table is owed to
    // the new session in definition order, that a metric set during the outage goes out
    // once and not first, and that a retired one is not restated.
    static void restate() {
        AppmsgTest.Cli c = started();
        c.cli.metricDef("app.a", 1, 4, "");
        X2cli.Metric b = c.cli.metricDef("app.b", 1, 4, "");
        X2cli.Metric e = c.cli.metricDef("app.e", 1, 4, "");
        c.login();
        c.cli.metricUndef(e);
        c.take();
        c.cli.lost();
        c.take();
        c.cli.tick(1_000_000_000L);
        c.take();
        c.cli.metricSet(b, 9);
        c.take();
        Check.ok(rows(c).isEmpty(), "nothing goes out with the connection down");
        c.login();
        Check.ok(rows(c).equals(List.of("def app.a " + X2cli.METRIC_ID_BASE + " " + AppmsgTest.PROC,
            "def app.b " + (X2cli.METRIC_ID_BASE + 1) + " " + AppmsgTest.PROC, "pub 1 9 1")), "the second login restates the table: " + rows(c));
    }

    // A refusal of a definition reaches the app under the definition's id, live or
    // retired, and ends nothing.
    static void refusal() {
        AppmsgTest.Cli c = started();
        X2cli.Metric a = c.cli.metricDef("app.a", 1, 4, "");
        c.login();
        x2.GUErrorMsg err = new x2.GUErrorMsg();
        err.request_id = AppmsgTest.rid(a.requestId);
        err.reason.value = x2.Reason.Unauthorized;
        err.text = "need w on /sys/cap/metric".getBytes(StandardCharsets.UTF_8);
        c.gw(err);
        List<x2.UAGwErrorMsg> got = c.events(x2.UAGwErrorMsg.class);
        Check.ok(got.size() == 1 && got.get(0).request_id.value == a.requestId, "the refusal reaches the app under the definition's id");
        c.cli.metricUndef(a);
        c.take();
        err.text = "late".getBytes(StandardCharsets.UTF_8);
        c.gw(err);
        got = c.events(x2.UAGwErrorMsg.class);
        Check.ok(got.size() == 1 && got.get(0).request_id.value == a.requestId && c.events(x2.UAEndedMsg.class).isEmpty(),
            "the late refusal reaches the app and ends nothing");
    }

    // Ask to settle, and check that the request goes out behind the table, once, and
    // that its answer settles and reaches the app.
    static void settle() {
        AppmsgTest.Cli c = started();
        X2cli.Metric a = c.cli.metricDef("app.a", 1, 4, "");
        c.cli.metricSet(a, 1);
        c.cli.metricSettleAsk();
        Check.ok(!c.cli.metricSettledQ(), "not settled before the login");
        c.login();
        List<String> sent = rows(c);
        Check.ok(sent.size() == 3 && sent.get(2).equals("end " + X2cli.METRIC_SETTLE_ID), "the request goes out behind the table: " + sent);
        Check.ok(!c.cli.metricSettledQ(), "not settled before the answer");
        c.end(AppmsgTest.rid(X2cli.METRIC_SETTLE_ID));
        Check.ok(c.cli.metricSettledQ() && c.events(x2.UAGwMsg.class).size() == 1, "the answer settles and reaches the app");
        c.take();
        Check.ok(rows(c).isEmpty(), "the settle goes out once");
        // the next login's session holds none of it: the request goes out again, and the
        // settle is not done until its answer
        c.cli.lost();
        c.take();
        c.cli.tick(1_000_000_000L);
        c.take();
        c.login();
        sent = rows(c);
        Check.ok(sent.size() == 3 && sent.get(2).equals("end " + X2cli.METRIC_SETTLE_ID) && !c.cli.metricSettledQ(),
            "the second login sends the request again: " + sent);
    }
}
