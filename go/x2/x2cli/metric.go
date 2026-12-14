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
// Source: go/x2/x2cli/metric.go
//
// The app's metrics, published through its session at the gateway, as
// lib_x2cli's metric.cpp does.  A client across the network has no ring to its
// node's monitor, so it hands its metrics to the gateway (UGDefMetricMsg,
// UGPubMetricMsg, UGUndefMetricMsg), which publishes them as its own under the
// head client. and the session's principal.  The x2cli library keeps the table,
// each metric's definition and latest value, because the gateway's copy ends
// with the session: every login restates the table on the new session, in the
// order the app defined it (txt/x2/x2cli.md, Client metrics).
//
// A metric's index is the session's handle for it, counted up for the process
// and never given to a second metric.  Its definition goes out under the request
// id MetricIdBase + index, in the range [2 * 2^40, 3 * 2^40) that the x2cli
// library's own ids never reach, so a refusal that comes back after the app
// retired the metric is still told from an error of the app's own.  Values are
// coalesced: a value set several times before the loop takes the library's
// outputs goes out once.

package x2cli

import (
	"algox2/go/gen/x2"
)

// MetricIdBase is the first request id value of a metric definition, 2 * 2^40.
const MetricIdBase = uint64(2) << 40

// metricSettleId is the request value of the settle request, far above any
// metric's index.
const metricSettleId = MetricIdBase + uint64(1)<<39

// Metric is one metric of the app (lib_x2cli's FMetric).  Its fields belong to
// the x2cli library; the app holds the pointer MetricDef returned, and passes it
// back to MetricSet, MetricSetN and MetricUndef.
type Metric struct {
	name    string
	typ     uint8
	unit    uint8
	label   string
	index   uint32 // the session's handle, which never repeats
	id      x2.RequestId
	value   uint64
	n       uint64
	defSent bool // the main connection's session holds the definition
	queued  bool // the metric is on the send list
	gone    bool // the app retired it
}

// Name returns the name the app defined the metric under, <client>.<name>.
func (m *Metric) Name() string { return m.name }

// RequestId returns the request id the metric's definition goes out under, and
// a refusal of it comes back under.
func (m *Metric) RequestId() x2.RequestId { return m.id }

// MetricIdQ says whether ID names a metric definition, live or retired: its
// value lies in [2 * 2^40, 3 * 2^40).  A gateway that refuses a definition
// answers UAGwErrorMsg under such an id, which ends neither the client nor its
// checkpoint, and which the app tells from its own errors by this.
func MetricIdQ(id x2.RequestId) bool {
	return id.Value >= MetricIdBase && id.Value < MetricIdBase+uint64(1)<<40
}

// MetricDef defines the metric NAME, of TYPE (an x2.MetricType_ value) in UNIT
// (an x2.Unit_ value), which the app publishes through its session, and returns
// it; a NAME already defined returns the metric it names (lib_x2cli's
// MetricDef).  NAME is <client>.<name>, and the gateway keeps it as
// client.<principal>.<client>.<name>.  LABEL is the metric's label tuple,
// printed: its head is the Prometheus family and each attribute a label, and
// empty leaves the metric off the /metrics page.  The call records the metric
// and returns; the definition is owed to the session and goes out once the
// connection is logged in.  A gateway that refuses it answers UAGwErrorMsg under
// the metric's RequestId, which ends neither the client nor its checkpoint.
func (c *X2cli) MetricDef(name string, typ, unit uint8, label string) *Metric {
	m := c.metricBy[name]
	if m == nil {
		m = &Metric{name: name, typ: typ, unit: unit, label: label, index: c.metricTop}
		m.id = x2.RequestId{ProcId: c.cfg.ProcId, Value: MetricIdBase + uint64(m.index)}
		c.metricTop++
		c.metrics = append(c.metrics, m)
		c.metricBy[name] = m
		c.metricQueue(m)
	}
	return m
}

// MetricSetN sets M to VALUE with N updates in all, and owes the new value to
// the session, when either differs from what M holds.  A value set again before
// the loop takes the outputs replaces the one owed (lib_x2cli's MetricSetN).
func (c *X2cli) MetricSetN(m *Metric, value, n uint64) {
	if !m.gone && (value != m.value || n != m.n) {
		m.value = value
		m.n = n
		c.metricQueue(m)
	}
}

// MetricSet sets M to VALUE, counting one update, when VALUE differs from the
// value M holds, since a reader learns only from a change (lib_x2cli's
// MetricSet).
func (c *X2cli) MetricSet(m *Metric, value uint64) {
	if !m.gone && value != m.value {
		c.MetricSetN(m, value, m.n+1)
	}
}

// MetricUndef retires M and forgets it (lib_x2cli's MetricUndef).  When the
// session holds its definition, the retirement goes out now; otherwise no
// session holds the metric, and the row alone goes.  A refusal of the
// definition that is still in flight comes back under M's RequestId, which
// MetricIdQ still tells from an error of the app's own.
func (c *X2cli) MetricUndef(m *Metric) {
	if !m.gone {
		if c.metricUp && c.phase == phUp && m.defSent {
			c.send(&x2.UGUndefMetricMsg{MetricIndex: m.index})
		}
		m.gone = true
		delete(c.metricBy, m.name)
		for i, o := range c.metrics {
			if o == m {
				c.metrics = append(c.metrics[:i], c.metrics[i+1:]...)
				break
			}
		}
		for i, o := range c.metricSend {
			if o == m {
				c.metricSend = append(c.metricSend[:i], c.metricSend[i+1:]...)
				break
			}
		}
		m.queued = false
	}
}

// MetricSettleAsk asks to hear that the gateway has handled every definition,
// value and retirement the app sent so far.  The request goes out behind them
// once the session holds the table, and MetricSettled turns true when the
// gateway answers it; the app also hears the answer as UAGwMsg, the end of the
// request.  A refusal of a definition comes back before the answer, since the
// gateway handles a connection's messages in order.  An app that ends right
// after its last set waits for this, or it would end with definitions unsent and
// refusals unheard.  Each ask covers what the app sent before it: an ask after an
// answer starts a new settle, and an ask while the request is in flight has
// another request follow its answer (metricEnd).
func (c *X2cli) MetricSettleAsk() {
	inflight := c.metricSettleOut && !c.metricSettleDone
	c.metricSettleOwed = true
	c.metricSettleOut = inflight
	c.metricSettleDone = false
	c.metricSettleAgain = inflight
}

// MetricSettled says whether the app asked to settle (MetricSettleAsk), nothing
// is owed to the session, and the gateway answered the request.
func (c *X2cli) MetricSettled() bool {
	return c.metricSettleOwed && c.metricSettleDone && len(c.metricSend) == 0
}

// metricQueue puts M on the send list, at the end, once.
func (c *X2cli) metricQueue(m *Metric) {
	if !m.queued {
		m.queued = true
		c.metricSend = append(c.metricSend, m)
	}
}

// metricRestate owes the whole table to the session that just logged in and
// holds none of it (lib_x2cli's MetricRestate): every definition and value goes
// out again, in the order the app defined them, so the gateway's metrics resume
// where the last session left them, and a gateway that refuses the metrics past
// its bound refuses the same ones on each login.  A settle answer that came on
// the session that is gone is forgotten, and the request goes out again.
func (c *X2cli) metricRestate() {
	c.metricSend = c.metricSend[:0]
	for _, m := range c.metrics {
		m.defSent = false
		m.queued = true
		c.metricSend = append(c.metricSend, m)
	}
	c.metricUp = true
	c.metricSettleOut = false
	c.metricSettleDone = false
	c.metricSettleAgain = false
}

// metricLost marks the session gone: nothing goes out until a login restates the
// table.
func (c *X2cli) metricLost() {
	c.metricUp = false
}

// metricFlush sends the session what the app owes it: each metric's definition,
// when its session does not hold it yet, then the metric's value when it has
// one, then the settle request the app asked for.  The loop takes the outputs
// after each call, so the values set in one call or one handler go out once.
func (c *X2cli) metricFlush() {
	if c.metricUp && c.phase == phUp {
		for _, m := range c.metricSend {
			m.queued = false
			if !m.defSent {
				c.send(&x2.UGDefMetricMsg{RequestId: m.id, MetricIndex: m.index, MetricType: x2.MetricType{Value: m.typ}, MetricUnit: x2.Unit{Value: m.unit}, MetricName: []byte(m.name), Label: []byte(m.label)})
				m.defSent = true
			}
			if m.n > 0 {
				c.send(&x2.UGPubMetricMsg{MetricIndex: m.index, Vlast: m.value, N: m.n})
			}
		}
		c.metricSend = c.metricSend[:0]
		if c.metricSettleOwed && !c.metricSettleOut {
			c.send(&x2.UGEndRequestMsg{RequestId: x2.RequestId{ProcId: c.cfg.ProcId, Value: metricSettleId}})
			c.metricSettleOut = true
		}
	}
}

// metricEnd takes the end MSG of a request: the answer to the settle request
// completes the settle, unless the app asked again while it was in flight: then
// another request goes out on the next flush, behind what the app sent since.  It
// returns whether MSG answers the settle request.
func (c *X2cli) metricEnd(msg *x2.GUEndRequestMsg) bool {
	ret := msg.RequestId.ProcId == c.cfg.ProcId && msg.RequestId.Value == metricSettleId && c.metricSettleOut
	if ret {
		again := c.metricSettleAgain
		c.metricSettleDone = !again
		c.metricSettleOut = !again
		c.metricSettleAgain = false
	}
	return ret
}
