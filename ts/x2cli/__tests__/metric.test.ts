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
// Target: tslib_x2cli (custom) -- The TypeScript client of X2: the x2cli library, its loop, its tools and its tests
// Source: ts/x2cli/__tests__/metric.test.ts
//

// The app's metrics of the x2cli library, driven by gateway frames: what goes out in
// which order, the restate on each login, the coalescing of values, the request ids
// of a definition and the refusal that comes back under one, and the settle.  The
// wire forms are the gateway's to check (atf_x2 metric.func, metric.error, metric.bound).
import { describe, it, expect } from 'vitest'
import * as x2 from '../../gen/x2_gen'
import * as ams from '../../gen/ams_gen'
import { METRIC_ID_BASE, MetricIdQ } from '../../lib_x2cli/x2cli'
import { AppRid, CLI_PROC, Cli, TypeOf, View } from './cli'

// The metric messages, and the end requests, that the last call of C sent the gateway,
// as text: def NAME ID, pub INDEX VALUE N, undef INDEX, or end ID.
function Rows(c: Cli): string[] {
  const ret: string[] = []
  for (const o of c.out) {
    if (o.kind !== 'gw') {
      continue
    }
    const typ = TypeOf(o.frame)
    if (typ === x2.x2_Msgtype.UGDefMetricMsg) {
      const m = x2.UGDefMetricMsg_Decode(View(o.frame), 0)
      ret.push(`def ${m.metric_name} ${m.request_id.value} ${m.request_id.proc_id.value}`)
    } else if (typ === x2.x2_Msgtype.UGPubMetricMsg) {
      const m = x2.UGPubMetricMsg_Decode(View(o.frame), 0)
      ret.push(`pub ${m.metric_index} ${m.vlast} ${m.n}`)
    } else if (typ === x2.x2_Msgtype.UGUndefMetricMsg) {
      ret.push(`undef ${x2.UGUndefMetricMsg_Decode(View(o.frame), 0).metric_index}`)
    } else if (typ === x2.x2_Msgtype.UGEndRequestMsg) {
      ret.push(`end ${x2.UGEndRequestMsg_Decode(View(o.frame), 0).request_id.value}`)
    }
  }
  return ret
}

// The UAGwErrorMsg events that the last call of C told the app.
function GwErrors(c: Cli): x2.UAGwErrorMsg[] {
  return c.out
    .filter((o) => o.kind === 'event' && TypeOf(o.frame) === x2.x2_Msgtype.UAGwErrorMsg)
    .map((o) => x2.UAGwErrorMsg_Decode(View((o as { frame: Uint8Array }).frame), 0))
}

// Start C and return it.
function Started(): Cli {
  const c = new Cli()
  c.call((x) => x.start())
  return c
}

const GAUGE = x2.MetricTypeEnum.gauge
const COUNT = x2.UnitEnum.count

describe('client metrics', () => {
  // Define metrics before the login, set one three times, and log in, and check what
  // goes out and when: nothing before the login; then each definition in the order the
  // app defined it, a's followed by its one value, 3 with 3 updates; two sets taken
  // once go out once; a retirement goes out, and its index is not given to the next
  // metric.
  it('defines, sets and retires', () => {
    const c = Started()
    const a = c.call((x) => x.metricDef('app.a', GAUGE, COUNT, 'app_a'))
    const b = c.call((x) => x.metricDef('app.b', x2.MetricTypeEnum.counter, COUNT))
    expect(c.call((x) => x.metricDef('app.a', 0, 0))).toBe(a)
    for (const v of [1n, 2n, 3n]) {
      c.call((x) => x.metricSet(a, v))
    }
    expect(Rows(c)).toEqual([])
    c.login()
    expect(Rows(c)).toEqual([
      `def app.a ${METRIC_ID_BASE} ${CLI_PROC}`,
      'pub 0 3 3',
      `def app.b ${METRIC_ID_BASE + 1n} ${CLI_PROC}`,
    ])
    expect(MetricIdQ(a.requestId) && MetricIdQ(b.requestId) && !MetricIdQ(5n)).toBe(true)
    c.cli.metricSet(a, 4n)
    c.call((x) => x.metricSet(a, 5n))
    expect(Rows(c)).toEqual(['pub 0 5 5'])
    c.call((x) => x.metricUndef(b))
    expect(Rows(c)).toEqual(['undef 1'])
    const d = c.call((x) => x.metricDef('app.d', GAUGE, COUNT))
    expect(d.requestId).toBe(METRIC_ID_BASE + 2n)
  })

  // Lose the connection and log in again, and check that the whole table is owed to
  // the new session in definition order, that a metric set during the outage goes out
  // once and not first, and that a retired one is not restated.
  it('restates the table in definition order', () => {
    const c = Started()
    c.call((x) => x.metricDef('app.a', GAUGE, COUNT))
    const b = c.call((x) => x.metricDef('app.b', GAUGE, COUNT))
    const e = c.call((x) => x.metricDef('app.e', GAUGE, COUNT))
    c.login()
    c.call((x) => x.metricUndef(e))
    c.call((x) => x.lost())
    c.call((x) => x.metricSet(b, 9n))
    expect(Rows(c)).toEqual([])
    c.login()
    expect(Rows(c)).toEqual([
      `def app.a ${METRIC_ID_BASE} ${CLI_PROC}`,
      `def app.b ${METRIC_ID_BASE + 1n} ${CLI_PROC}`,
      'pub 1 9 1',
    ])
  })

  // A refusal of a definition reaches the app under the definition's id, live or
  // retired, and ends nothing.
  it('tells a refusal under the definition id and goes on', () => {
    const c = Started()
    const a = c.call((x) => x.metricDef('app.a', GAUGE, COUNT))
    c.login()
    const err = new x2.GUErrorMsg(AppRid(a.requestId), new x2.Reason(x2.ReasonEnum.Unauthorized), 'need w on /sys/cap/metric')
    c.gw(x2.GUErrorMsg_Encode, err)
    expect(GwErrors(c).map((m) => m.request_id.value)).toEqual([a.requestId])
    c.call((x) => x.metricUndef(a))
    c.gw(x2.GUErrorMsg_Encode, new x2.GUErrorMsg(AppRid(a.requestId), new x2.Reason(x2.ReasonEnum.Unauthorized), 'late'))
    expect(GwErrors(c).map((m) => m.request_id.value)).toEqual([a.requestId])
    expect(c.types()).not.toContain(x2.x2_Msgtype.UAEndedMsg)
    expect(c.cli.endedQ()).toBe(false)
  })

  // Ask to settle, and check that the request goes out behind the table, once, and
  // that its answer settles and reaches the app.
  it('settles behind the table', () => {
    const c = Started()
    const a = c.call((x) => x.metricDef('app.a', GAUGE, COUNT))
    c.call((x) => x.metricSet(a, 1n))
    c.call((x) => x.metricSettleAsk())
    expect(c.cli.metricSettled()).toBe(false)
    c.login()
    const rows = Rows(c)
    expect(rows).toHaveLength(3)
    expect(rows[2]).toBe(`end ${METRIC_ID_BASE + (1n << 39n)}`)
    expect(c.cli.metricSettled()).toBe(false)
    const id = AppRid(BigInt(rows[2].slice(4)))
    c.gw(x2.GUEndRequestMsg_Encode, new x2.GUEndRequestMsg(id, new ams.ProcId(), 0, ''))
    expect(c.cli.metricSettled()).toBe(true)
    expect(c.types()).toContain(x2.x2_Msgtype.UAGwMsg)
    c.call(() => undefined)
    expect(Rows(c)).toEqual([])
    // the next login's session holds none of it: the request goes out again, and the
    // settle is not done until its answer
    c.call((x) => x.lost())
    c.login()
    expect(Rows(c)[2]).toBe(`end ${METRIC_ID_BASE + (1n << 39n)}`)
    expect(c.cli.metricSettled()).toBe(false)
  })
})
