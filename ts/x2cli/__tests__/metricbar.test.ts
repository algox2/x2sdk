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
// Source: ts/x2cli/__tests__/metricbar.test.ts
//

// lib_x2cli's MetricBar codec: the decoder of a metric bar block and its values.
import { describe, it, expect } from 'vitest'
import { MetricBar } from '../../gen/x2_gen'
import { decodeMetricBar, metricValue } from '../../lib_x2cli/metricbar'

// The fixtures of the lib_x2prot.MetricBarCodec unittest, as the C++ encoder
// writes them, so the two decoders are pinned to the same bytes.
const hex = (s: string): Uint8Array =>
  new Uint8Array(s === '' ? [] : s.split(' ').map((d) => parseInt(d, 16)))

const bar = (vmin: bigint, vmax: bigint, vend: bigint, vsum: bigint, nsec: bigint, n: bigint) =>
  new MetricBar(vmin, vmax, vend, vsum, nsec, n)

const STILL = 'c8 01 00 00 1b 00 00 1c 00 00 1c 00 00 1c 02 00 00 1b 00 00 1c'
const MOVING = '16 03 00 20 02 02 00 03 00 02 01 00 0a 02 01 00 0a 02 00 00 01 06 01 03 02'
const EDGE = '01 02 00 00 00 01 02 01 02 02 00 00 02'
const BELOW = '11 1e 02 01 02 00 02 00 02 00 02 00'

const moving = [
  bar(10n, 12n, 11n, 1n, 1n, 3n),
  bar(9n, 11n, 9n, 0n, 1n, 2n),
  bar(9n, 9n, 9n, 0n, 1n, 0n),
  bar(20n, 25n, 25n, 5n, 1n, 1n),
]

const below = [bar(-10n, -8n, -9n, 1n, 1n, 1n), bar(5n, 6n, 6n, 1n, 1n, 1n)]

describe('decodeMetricBar', () => {
  it('decodes a block that holds still', () => {
    expect(decodeMetricBar(hex(STILL), 30)).toEqual({
      bar: Array.from({ length: 30 }, () => bar(100n, 100n, 100n, 0n, 1n, 0n)),
      digits: 0,
    })
  })
  it('decodes a moving block, and the digits that end it', () => {
    expect(decodeMetricBar(hex(MOVING), 4)).toEqual({ bar: moving, digits: 0 })
    expect(decodeMetricBar(hex(`${MOVING} 03`), 4)).toEqual({ bar: moving, digits: 3 })
  })
  it('decodes values below zero', () => {
    expect(decodeMetricBar(hex(BELOW), 2)).toEqual({ bar: below, digits: 0 })
  })
  it('decodes the ends of the 64-bit range', () => {
    const top = (1n << 64n) - 1n
    expect(decodeMetricBar(hex(EDGE), 2)).toEqual({
      bar: [bar(0n, -1n, -1n, top, 1n, 0n), bar(0n, 0n, 0n, 0n, 1n, 1n)],
      digits: 0,
    })
  })
  it('decodes a block of no bars from no bytes', () => {
    expect(decodeMetricBar(hex(''), 0)).toEqual({ bar: [], digits: 0 })
  })
  it('refuses bytes and a bar count that disagree', () => {
    expect(decodeMetricBar(hex(STILL), 29)).toBeNull()
    expect(decodeMetricBar(hex(STILL), 31)).toBeNull()
    expect(decodeMetricBar(hex(MOVING), 3)).toBeNull()
    expect(decodeMetricBar(hex('80'), 1)).toBeNull()
    expect(decodeMetricBar(hex('00 00 ff ff ff ff ff ff ff ff ff 01'), 3)).toBeNull()
    expect(decodeMetricBar(hex('00'), 0)).toBeNull()
  })
  it('refuses digits of 0, past 9, or twice', () => {
    expect(decodeMetricBar(hex(`${MOVING} 00`), 4)).toBeNull()
    expect(decodeMetricBar(hex(`${MOVING} 0a`), 4)).toBeNull()
    expect(decodeMetricBar(hex(`${MOVING} 03 03`), 4)).toBeNull()
  })
})

describe('metricValue', () => {
  it('reads a value and a sum of their digits', () => {
    expect(metricValue(12345n, 3)).toBe(12.345)
    expect(metricValue(-1500n, 3)).toBe(-1.5)
    expect(metricValue(7n, 0)).toBe(7)
    expect(metricValue(-2000n, 3) + metricValue(6000n, 3) / 4).toBe(-0.5)
  })
})
