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
// Source: ts/x2cli/__tests__/print.test.ts
//

// The lib_x2cli printers and null tests for values off the wire: a process id,
// a stream's container, an fsid and a client signature.  Each prints the text
// its C++ counterpart prints, so a value decoded here compares against one that
// arrived as text over REST.
import { describe, it, expect } from 'vitest'
import * as x2 from '../../gen/x2_gen'
import * as ams from '../../gen/ams_gen'
import * as algo from '../../gen/algo_gen'
import {
  ProcId_Name,
  StreamOf,
  StreamId_Print,
  StreamId_Read,
  Uuid_Print,
  NullUuidQ,
  Signature_Print,
  NullSignatureQ,
  SsimVal,
} from '../../lib_x2cli'

function procId(proctype: number, nodeidx: number, procidx: number): ams.ProcId {
  const p = new ams.ProcId()
  p.proctype = proctype
  p.nodeidx = nodeidx
  p.procidx = procidx
  return p
}

describe('ProcId_Name', () => {
  it('prints proctype, node and index as the conn and proc tables do', () => {
    expect(ProcId_Name(procId(ams.ProctypeEnum.x2gw, 0, 0))).toBe('x2gw-0-0')
    expect(ProcId_Name(procId(ams.ProctypeEnum.ext, 3, 2))).toBe('ext-3-2')
  })

  // A peer of a newer build may name a proctype this bundle has no name for.
  it('prints a proctype it has no name for as its number', () => {
    expect(ProcId_Name(procId(200, 1, 4))).toBe('pt200-1-4')
  })
})

describe('StreamOf', () => {
  it('strips the lane and keeps the partition and the stream', () => {
    expect(StreamId_Print(StreamOf(StreamId_Read('1.2.3')!))).toBe('1.2')
    expect(StreamId_Print(StreamOf(StreamId_Read('x.7.0')!))).toBe('x.7')
  })

  it('leaves an id that names no lane as it was', () => {
    const id = StreamId_Read('4.5')!
    expect(StreamOf(id).value).toBe(id.value)
  })

  it('returns a new id and leaves its argument alone', () => {
    const id = StreamId_Read('1.2.3')!
    const before = id.value
    expect(StreamOf(id)).not.toBe(id)
    expect(id.value).toBe(before)
  })
})

describe('Uuid_Print and NullUuidQ', () => {
  it('prints the sixteen bytes in the 8-4-4-4-12 form', () => {
    const uuid = new algo.Uuid(Uint8Array.from({ length: 16 }, (_, i) => i))
    expect(Uuid_Print(uuid)).toBe('00010203-0405-0607-0809-0a0b0c0d0e0f')
  })

  it('reads an all-zero uuid as absent and prints it as zeroes', () => {
    const uuid = new algo.Uuid(new Uint8Array(16))
    expect(NullUuidQ(uuid)).toBe(true)
    expect(Uuid_Print(uuid)).toBe('00000000-0000-0000-0000-000000000000')
  })

  it('reads one nonzero byte as present', () => {
    const bytes = new Uint8Array(16)
    bytes[15] = 1
    expect(NullUuidQ(new algo.Uuid(bytes))).toBe(false)
  })
})

describe('Signature_Print and NullSignatureQ', () => {
  it('prints the twenty bytes as forty hex digits', () => {
    const sig = new algo.Signature(Uint8Array.from({ length: 20 }, (_, i) => 0xf0 + (i % 16)))
    expect(Signature_Print(sig)).toBe('f0f1f2f3f4f5f6f7f8f9fafbfcfdfefff0f1f2f3')
  })

  it('reads the zero digest as absent', () => {
    expect(NullSignatureQ(new algo.Signature(new Uint8Array(20)))).toBe(true)
    const bytes = new Uint8Array(20)
    bytes[0] = 1
    expect(NullSignatureQ(new algo.Signature(bytes))).toBe(false)
  })

  // A connect claiming no signature sends the zero digest, and the gateway
  // skips its check on it (wire-send.test.ts, WsSendConnect).
  it('reads the signature a default connect carries as absent', () => {
    const msg = new x2.UGConnectMsg()
    const scratch = new Uint8Array(x2.UGConnectMsg.size())
    x2.UGConnectMsg_Encode(new DataView(scratch.buffer), 0, msg)
    const decoded = x2.UGConnectMsg_Decode(new DataView(scratch.buffer), 0)
    expect(NullSignatureQ(decoded.signature)).toBe(true)
  })
})

// Print each value as an ssim value, and check that the text is what the C++
// printer algo::strptr_PrintSsim prints for the same value.
describe('SsimVal', () => {
  it.each([
    ['partclose', 'partclose'],
    ['', '""'],
    ['/public/w-%', '/public/w-%'],
    ['user:+rw', 'user:+rw'],
    ['-dash', '-dash'],
    ['a\nb', '"a\\nb"'],
    ['tab\there', '"tab\\there"'],
    ['cr\r', '"cr\\r"'],
    ['bell\u0007', '"bell\\007"'],
    ['\u0001', '"\\001"'],
    ['del\u007f', '"del\\177"'],
    ['\u001b[0m', '"\\033[0m"'],
    ['q"uote', `'q"uote'`],
    ["it's", `"it's"`],
    [`both'"`, `"both'\\""`],
    [`a"b'c'd`, `"a\\"b'c'd"`],
    [`x"y"z'`, `'x"y"z\\''`],
    ['back\\slash', '"back\\\\slash"'],
    ['sp ace', '"sp ace"'],
    ['café', '"café"'],
    ['a b', '"a b"'],
    ['\ud800', '"\\355\\240\\200"'],
    ['\ufffd', '"\ufffd"'],
  ])('prints %j as %s', (val, want) => {
    expect(SsimVal(val)).toBe(want)
  })
})
