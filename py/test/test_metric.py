# Copyright (C) 2026 AlgoX2 Corp
#
# License: Apache
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# Target: pylib_x2cli (custom) -- The pure-Python client of X2: the x2cli library, its loop, its tools and its tests
# Source: py/test/test_metric.py
#

"""The app's metrics of the x2cli library, driven by gateway frames: what goes out in
which order, the restate on each login, the coalescing of values, the request ids of a
definition and the refusal that comes back under one, and the settle.  The wire forms
are the gateway's to check (atf_x2 metric.func, metric.error, metric.bound)."""

import unittest

from gen import x2_gen

import x2
from x2 import x2cli

from test.test_x2cli import Cli, _PROC, frame, rid


def metrics(out):
    """The metric messages, and the end requests, among the outputs OUT, in order."""
    kinds = {m.TYPE: m for m in (x2_gen.UGDefMetricMsg, x2_gen.UGPubMetricMsg, x2_gen.UGUndefMetricMsg,
                                 x2_gen.UGEndRequestMsg)}
    return [kinds[int.from_bytes(o[:4], 'little')].decode(o) for o in out
            if isinstance(o, bytes) and int.from_bytes(o[:4], 'little') in kinds]


def events(out, cls):
    """The events among OUT of the generated class CLS."""
    return [o for o in out if isinstance(o, cls)]


class TestMetric(unittest.TestCase):
    def test_define_set_undef(self):
        """Define metrics before the login, set one three times, and log in:
        1. Define a and b, set a to 1, 2 and 3, and check that nothing goes out
           before the login.
        2. Log in, and check that each definition goes out in the order the app
           defined it, a's followed by its one value, 3 with 3 updates; b has no
           value.
        3. Set a to 4 and 5 and take the outputs once, and check that one value
           goes out.
        4. Retire b, and check that its retirement goes out and its index is
           not given to the next metric."""
        c = Cli()
        c.cli.start()
        a = c.cli.metric_def(b'app.a', x2_gen.MetricType_gauge, x2_gen.Unit_count, b'app_a')
        b = c.cli.metric_def(b'app.b', x2_gen.MetricType_counter, x2_gen.Unit_count)
        self.assertIs(c.cli.metric_def(b'app.a', 0, 0), a)
        for v in (1, 2, 3):
            c.cli.metric_set(a, v)
        self.assertEqual(metrics(c.take()), [])
        sent = metrics(c.login())
        self.assertEqual([type(m) for m in sent],
                         [x2_gen.UGDefMetricMsg, x2_gen.UGPubMetricMsg, x2_gen.UGDefMetricMsg])
        self.assertEqual((bytes(sent[0].metric_name), sent[0].request_id.value, sent[0].request_id.proc_id.value),
                         (b'app.a', x2cli.METRIC_ID_BASE, _PROC))
        self.assertEqual((sent[1].vlast, sent[1].n), (3, 3))
        self.assertEqual(bytes(sent[2].metric_name), b'app.b')
        self.assertTrue(x2.metric_id_q(a.request_id) and x2.metric_id_q(b.request_id))
        self.assertFalse(x2.metric_id_q(rid(5).value))
        c.cli.metric_set(a, 4)
        c.cli.metric_set(a, 5)
        sent = metrics(c.take())
        self.assertEqual([(m.vlast, m.n) for m in sent], [(5, 5)])
        c.cli.metric_undef(b)
        sent = metrics(c.take())
        self.assertEqual([(type(m), m.metric_index) for m in sent], [(x2_gen.UGUndefMetricMsg, 1)])
        d = c.cli.metric_def(b'app.d', x2_gen.MetricType_gauge, x2_gen.Unit_count)
        self.assertEqual(d.request_id, x2cli.METRIC_ID_BASE + 2)

    def test_restate_in_definition_order(self):
        """Lose the connection and log in again, and check that the whole table is
        owed to the new session in definition order, that a metric set during the
        outage goes out once and not first, and that a retired one is not
        restated."""
        c = Cli()
        c.cli.start()
        c.cli.metric_def(b'app.a', 1, 4)
        b = c.cli.metric_def(b'app.b', 1, 4)
        e = c.cli.metric_def(b'app.e', 1, 4)
        c.login()
        c.cli.metric_undef(e)
        c.take()
        c.cli.lost()
        c.take()
        c.cli.metric_set(b, 9)
        self.assertEqual(metrics(c.take()), [])
        sent = metrics(c.relogin())
        self.assertEqual([type(m) for m in sent],
                         [x2_gen.UGDefMetricMsg, x2_gen.UGDefMetricMsg, x2_gen.UGPubMetricMsg])
        self.assertEqual([bytes(m.metric_name) for m in sent[:2]], [b'app.a', b'app.b'])
        self.assertEqual(sent[2].vlast, 9)

    def test_refusal_ends_nothing(self):
        """Refuse a definition, live and retired, and check that the app hears it
        under the definition's id and that nothing ends."""
        c = Cli()
        c.cli.start()
        a = c.cli.metric_def(b'app.a', 1, 4)
        c.login()
        id_ = rid(a.request_id)
        c.cli.frame(frame(x2_gen.GUErrorMsg(request_id=id_, reason=x2_gen.Reason(x2_gen.Reason_Unauthorized),
                                            text=b'need w on /sys/cap/metric')))
        got = events(c.take(), x2_gen.UAGwErrorMsg)
        self.assertEqual([g.request_id.value for g in got], [a.request_id])
        c.cli.metric_undef(a)
        c.take()
        c.cli.frame(frame(x2_gen.GUErrorMsg(request_id=id_, reason=x2_gen.Reason(x2_gen.Reason_Unauthorized),
                                            text=b'late')))
        out = c.take()
        self.assertEqual([g.request_id.value for g in events(out, x2_gen.UAGwErrorMsg)], [a.request_id])
        self.assertEqual(events(out, x2_gen.UAEndedMsg), [])
        self.assertNotEqual(c.cli.phase, 'ended')

    def test_settle(self):
        """Ask to settle, and check that the request goes out behind the table,
        once, and that its answer settles and reaches the app."""
        c = Cli()
        c.cli.start()
        a = c.cli.metric_def(b'app.a', 1, 4)
        c.cli.metric_set(a, 1)
        c.cli.metric_settle_ask()
        self.assertFalse(c.cli.metric_settled())
        sent = metrics(c.login())
        self.assertEqual([type(m) for m in sent],
                         [x2_gen.UGDefMetricMsg, x2_gen.UGPubMetricMsg, x2_gen.UGEndRequestMsg])
        self.assertFalse(c.cli.metric_settled())
        c.cli.frame(frame(x2_gen.GUEndRequestMsg(request_id=sent[2].request_id)))
        out = c.take()
        self.assertTrue(c.cli.metric_settled())
        self.assertEqual(len(events(out, x2_gen.UAGwMsg)), 1)
        self.assertEqual(metrics(c.take()), [])
        # the next login's session holds none of it: the request goes out again, and the
        # settle is not done until its answer
        sent = metrics(c.relogin())
        self.assertEqual([type(m) for m in sent],
                         [x2_gen.UGDefMetricMsg, x2_gen.UGPubMetricMsg, x2_gen.UGEndRequestMsg])
        self.assertFalse(c.cli.metric_settled())


if __name__ == '__main__':
    unittest.main()
