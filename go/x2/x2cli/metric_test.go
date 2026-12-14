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
// Target: golib_x2cli (custom) -- The Go client of X2: the x2cli library, its loop, its tools and its tests
// Source: go/x2/x2cli/metric_test.go
//
// The app's metrics: what goes out in which order, the restate on each login, the
// coalescing of values, the request ids of a definition and the refusal that comes
// back under one, and the settle.  The conformance of the wire forms is the gateway's
// to check (atf_x2 metric.func, metric.error, metric.bound).

package x2cli

import (
	"encoding/binary"
	"testing"

	"algox2/go/gen/ams"
	"algox2/go/gen/x2"
)

// sentMetric is a metric message among the frames of an output.
type sentMetric struct {
	typ   uint32
	index uint32
	value uint64
	n     uint64
	id    x2.RequestId
	name  string
}

// metricFrames returns the metric messages, and the end requests, among OUTS that
// went to the gateway, in order.
func metricFrames(t *testing.T, outs []Out) []sentMetric {
	t.Helper()
	var ret []sentMetric
	for _, out := range outs {
		for buf := out.Frame; out.Kind == OutSend && len(buf) >= 8; {
			n := int(binary.LittleEndian.Uint32(buf[4:]))
			switch cliType(buf) {
			case x2.UGDefMetricMsg_Type:
				var m x2.UGDefMetricMsg
				if err := m.Decode(buf[:n]); err != nil {
					t.Fatal(err)
				}
				ret = append(ret, sentMetric{typ: x2.UGDefMetricMsg_Type, index: m.MetricIndex, id: m.RequestId, name: string(m.MetricName)})
			case x2.UGPubMetricMsg_Type:
				var m x2.UGPubMetricMsg
				if err := m.Decode(buf[:n]); err != nil {
					t.Fatal(err)
				}
				ret = append(ret, sentMetric{typ: x2.UGPubMetricMsg_Type, index: m.MetricIndex, value: m.Vlast, n: m.N})
			case x2.UGUndefMetricMsg_Type:
				var m x2.UGUndefMetricMsg
				if err := m.Decode(buf[:n]); err != nil {
					t.Fatal(err)
				}
				ret = append(ret, sentMetric{typ: x2.UGUndefMetricMsg_Type, index: m.MetricIndex})
			case x2.UGEndRequestMsg_Type:
				var m x2.UGEndRequestMsg
				if err := m.Decode(buf[:n]); err != nil {
					t.Fatal(err)
				}
				ret = append(ret, sentMetric{typ: x2.UGEndRequestMsg_Type, id: m.RequestId})
			}
			buf = buf[n:]
		}
	}
	return ret
}

// Define metrics before the login, set one three times, log in, and check what goes
// out and when:
//  1. Define a and b, set a to 1, 2 and 3, and check that nothing goes out before the
//     login.
//  2. Log in, and check that each definition goes out in the order the app defined it,
//     a's followed by its one value, 3 with 3 updates; b has no value.
//  3. Set a to 4 twice and take the outputs once, and check that one value goes out.
//  4. Retire b, and check that its retirement goes out and its index is not given to
//     the next metric.
func TestMetricDefineSetUndef(t *testing.T) {
	c := started()
	a := c.MetricDef("app.a", x2.MetricType_gauge, x2.Unit_count, "app_a")
	b := c.MetricDef("app.b", x2.MetricType_counter, x2.Unit_count, "")
	if c.MetricDef("app.a", 0, 0, "") != a {
		t.Fatalf("a second definition of a name made another metric")
	}
	c.MetricSet(a, 1)
	c.MetricSet(a, 2)
	c.MetricSet(a, 3)
	if n := len(metricFrames(t, c.Take())); n != 0 {
		t.Fatalf("%d metric messages before the login", n)
	}
	login(c)
	sent := metricFrames(t, c.Take())
	if len(sent) != 3 || sent[0].typ != x2.UGDefMetricMsg_Type || sent[0].name != "app.a" || sent[0].id != a.RequestId() ||
		sent[1].typ != x2.UGPubMetricMsg_Type || sent[1].value != 3 || sent[1].n != 3 ||
		sent[2].typ != x2.UGDefMetricMsg_Type || sent[2].name != "app.b" {
		t.Fatalf("the login sent %+v", sent)
	}
	if !MetricIdQ(a.RequestId()) || !MetricIdQ(b.RequestId()) || a.RequestId().ProcId.Value != 7 || a.RequestId().Value != MetricIdBase {
		t.Fatalf("the ids are %+v %+v", a.RequestId(), b.RequestId())
	}
	c.MetricSet(a, 4)
	c.MetricSet(a, 5)
	sent = metricFrames(t, c.Take())
	if len(sent) != 1 || sent[0].typ != x2.UGPubMetricMsg_Type || sent[0].value != 5 || sent[0].n != 5 {
		t.Fatalf("two sets sent %+v", sent)
	}
	c.MetricUndef(b)
	sent = metricFrames(t, c.Take())
	if len(sent) != 1 || sent[0].typ != x2.UGUndefMetricMsg_Type || sent[0].index != 1 {
		t.Fatalf("the retirement sent %+v", sent)
	}
	d := c.MetricDef("app.d", x2.MetricType_gauge, x2.Unit_count, "")
	if d.RequestId().Value != MetricIdBase+2 {
		t.Fatalf("a retired index was given again: %+v", d.RequestId())
	}
}

// Lose the connection and log in again, and check that the whole table is owed to the
// new session in definition order, that a metric set during the outage goes out once
// and not first, and that a retired one is not restated:
func TestMetricRestate(t *testing.T) {
	c := started()
	a := c.MetricDef("app.a", x2.MetricType_gauge, x2.Unit_count, "")
	b := c.MetricDef("app.b", x2.MetricType_gauge, x2.Unit_count, "")
	e := c.MetricDef("app.e", x2.MetricType_gauge, x2.Unit_count, "")
	login(c)
	c.Take()
	c.MetricUndef(e)
	c.Take()
	c.Lost()
	c.Tick(1)
	c.MetricSet(b, 9)
	if n := len(metricFrames(t, c.Take())); n != 0 {
		t.Fatalf("%d metric messages with the connection down", n)
	}
	login(c)
	sent := metricFrames(t, c.Take())
	if len(sent) != 3 || sent[0].name != "app.a" || sent[1].name != "app.b" || sent[2].typ != x2.UGPubMetricMsg_Type || sent[2].value != 9 {
		t.Fatalf("the second login sent %+v", sent)
	}
	_ = a
}

// A refusal of a definition reaches the app under the definition's id, live or retired,
// and ends nothing:
func TestMetricRefusal(t *testing.T) {
	c := New(Config{ProcId: ams.ProcId{Value: 7}, ConnMaxRetry: 5})
	c.Start()
	c.Take()
	a := c.MetricDef("app.a", x2.MetricType_gauge, x2.Unit_count, "")
	login(c)
	c.Take()
	c.Frame(encode(&x2.GUErrorMsg{RequestId: a.RequestId(), Reason: x2.Reason{Value: x2.Reason_Unauthorized}, Text: []byte("need w on /sys/cap/metric")}))
	got := events[*x2.UAGwErrorMsg](c.Take())
	if len(got) != 1 || got[0].RequestId != a.RequestId() {
		t.Fatalf("the refusal told %+v", got)
	}
	id := a.RequestId()
	c.MetricUndef(a)
	c.Take()
	c.Frame(encode(&x2.GUErrorMsg{RequestId: id, Reason: x2.Reason{Value: x2.Reason_Unauthorized}, Text: []byte("late")}))
	outs := c.Take()
	got = events[*x2.UAGwErrorMsg](outs)
	if len(got) != 1 || got[0].RequestId != id || len(events[*x2.UAEndedMsg](outs)) != 0 || c.phase != phUp {
		t.Fatalf("the late refusal told %+v, phase %d", outs, c.phase)
	}
}

// Ask to settle, and check that the request goes out behind the table, once, and that
// its answer settles and reaches the app:
func TestMetricSettle(t *testing.T) {
	c := started()
	a := c.MetricDef("app.a", x2.MetricType_gauge, x2.Unit_count, "")
	c.MetricSet(a, 1)
	c.MetricSettleAsk()
	if c.MetricSettled() {
		t.Fatalf("settled before the login")
	}
	login(c)
	sent := metricFrames(t, c.Take())
	if len(sent) != 3 || sent[2].typ != x2.UGEndRequestMsg_Type || sent[2].id.Value != metricSettleId {
		t.Fatalf("the login sent %+v", sent)
	}
	if c.MetricSettled() {
		t.Fatalf("settled before the answer")
	}
	c.Frame(encode(&x2.GUEndRequestMsg{RequestId: sent[2].id}))
	outs := c.Take()
	if !c.MetricSettled() || len(events[*x2.UAGwMsg](outs)) != 1 {
		t.Fatalf("the answer did not settle: %+v", outs)
	}
	if n := len(metricFrames(t, c.Take())); n != 0 {
		t.Fatalf("the settle went out twice")
	}
	// the next login's session holds none of it: the request goes out again, and the
	// answer of the first one no longer counts
	c.Lost()
	c.Tick(1)
	c.Take()
	login(c)
	sent = metricFrames(t, c.Take())
	if len(sent) != 3 || sent[2].typ != x2.UGEndRequestMsg_Type || sent[2].id.Value != metricSettleId || c.MetricSettled() {
		t.Fatalf("the second login sent %+v, settled %v", sent, c.MetricSettled())
	}
}
