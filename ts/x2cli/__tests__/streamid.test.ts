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
// Source: ts/x2cli/__tests__/streamid.test.ts
//

import { describe, it, expect } from 'vitest'
import { StreamId_Print, StreamId_Read } from '../../lib_x2cli'
import * as x2 from '../../gen/x2_gen'

// Guards the Dewey form of StreamId against the backend printer/reader in lib_prot

describe('StreamId_Print', () => {
  it('prints the null id as x', () => {
    expect(StreamId_Print(new x2.StreamId())).toBe('x')
  })
  it('prints a partition-less stream as x.<stream>', () => {
    expect(StreamId_Print(StreamId_Read('x.7')!)).toBe('x.7')
  })
  it('prints a partition-bearing stream as <part>.<stream>', () => {
    expect(StreamId_Print(StreamId_Read('2.7')!)).toBe('2.7')
  })
  it('prints a lane with an absent stream axis as <part>.x.<lane>', () => {
    expect(StreamId_Print(StreamId_Read('2.x.3')!)).toBe('2.x.3')
  })
  it('omits absent trailing axes', () => {
    expect(StreamId_Print(StreamId_Read('5')!)).toBe('5')
  })
})

describe('StreamId_Read', () => {
  it('places each axis at its bit offset', () => {
    expect(StreamId_Read('0.0')!.value).toBe((0x3ffn << 0n) | 0n) // lane absent, part=0, stream=0
    expect(StreamId_Read('2.7')!.value).toBe((2n << 52n) | (7n << 10n) | 0x3ffn)
    expect(StreamId_Read('x.7')!.value).toBe((0xfffn << 52n) | (7n << 10n) | 0x3ffn)
  })
  it('reads missing trailing axes as absent', () => {
    expect(StreamId_Read('x')!.value).toBe(new x2.StreamId().value)
  })
  it('rejects an axis at or above its absent value', () => {
    expect(StreamId_Read('4095.0')).toBeNull() // part all-ones must not be written as a number
    expect(StreamId_Read('4094.0')).not.toBeNull()
    expect(StreamId_Read('0.0.1023')).toBeNull()
  })
  it('rejects empty input, extra axes, and non-numeric tokens', () => {
    expect(StreamId_Read('')).toBeNull()
    expect(StreamId_Read('1.2.3.4')).toBeNull()
    expect(StreamId_Read('a.b')).toBeNull()
  })
  // The C++ parser reads each axis with the shared numeric reader
  // (u64_ReadStrptrMaybe); the TS reader must accept the same strings.
  it('ends the axis list at a trailing separator, as the C++ parser does', () => {
    const part1 = new x2.StreamId()
    part1.part = 1
    expect(StreamId_Read('1.')!.value).toBe(part1.value)
    expect(StreamId_Read('1.2.3.')!.value).toBe(StreamId_Read('1.2.3')!.value)
    expect(StreamId_Read('1.2.3.4.')).toBeNull() // a fourth axis is still a fourth axis
  })
  it('reads an empty axis token as 0', () => {
    expect(StreamId_Read('1..2')!.value).toBe(StreamId_Read('1.0.2')!.value)
    expect(StreamId_Read('.')!.value).toBe(StreamId_Read('0')!.value)
  })
  it('skips leading whitespace in an axis token, but fails a whitespace-only one', () => {
    expect(StreamId_Read(' 2.7')!.value).toBe(StreamId_Read('2.7')!.value)
    expect(StreamId_Read('2.\t7')!.value).toBe(StreamId_Read('2.7')!.value)
    expect(StreamId_Read(' ')).toBeNull()
    expect(StreamId_Read(' x.7')).toBeNull() // " x" is neither the literal x nor a number
  })
  it('reads a 0x-prefixed axis as hex', () => {
    expect(StreamId_Read('0x10.7')!.value).toBe(StreamId_Read('16.7')!.value)
    expect(StreamId_Read('0x')).toBeNull() // prefix with no digits
  })
  it('wraps hex digits modulo 2^64, as the C++ u64 reader does', () => {
    expect(StreamId_Read('0x10000000000000002.7')!.value).toBe(StreamId_Read('2.7')!.value)
  })
  it('accepts an explicit sign; a negative value reads as 0', () => {
    expect(StreamId_Read('+2.7')!.value).toBe(StreamId_Read('2.7')!.value)
    expect(StreamId_Read('-2.7')!.value).toBe(StreamId_Read('0.7')!.value)
  })
  it('stops an axis at the first non-digit and ignores the rest', () => {
    expect(StreamId_Read('2min.7')!.value).toBe(StreamId_Read('2.7')!.value)
  })
  it('round-trips through print', () => {
    for (const s of ['x', '0', 'x.7', '2.7', '2.x.3', '0.0.0', '4094.4398046511102.1022']) {
      expect(StreamId_Print(StreamId_Read(s)!)).toBe(s)
    }
  })
})
