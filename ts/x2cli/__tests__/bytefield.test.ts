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
// Source: ts/x2cli/__tests__/bytefield.test.ts
//

// Write bytes that are no UTF-8 into each x2 field that carries bytes, and
// check that the generated codec reads back the same bytes.
// 1. Encode a message whose byte field holds the double 12.75 and 0xff.
// 2. Check that the frame is the header plus exactly those bytes.
// 3. Decode the frame and check that the field holds the same bytes.
// 4. Check that RawRecord writes bytes as they are and RawText reads text back.
// 5. Check that GetSchemaId hashes a text and its UTF-8 bytes to one id.
// 6. Check that IndexfldBytesQ reads a varlen of u8 as bytes and a fixed u8 as none.
import { describe, it, expect } from 'vitest'
import * as x2 from '../../gen/x2_gen'
import { FldtypeEnum, Uuid } from '../../gen/algo_gen'
import { RawRecord, RawText } from '../../lib_x2cli/client'
import { GetSchemaId, IndexfldBytesQ } from '../../lib_x2cli/lib_x2prot'

// 12.75 as a little-endian double is 00 00 00 00 00 80 29 40; 0x80 and 0xff
// are no UTF-8, and a UTF-8 decode turns each into U+FFFD.
const BYTES = Uint8Array.from([0, 0, 0, 0, 0, 0x80, 0x29, 0x40, 0xff])

// The frame ENC writes for MSG.
function Frame<T>(enc: (view: DataView, offset: number, msg: T) => number, msg: T): Uint8Array {
  const buf = new Uint8Array(256)
  return buf.slice(0, enc(new DataView(buf.buffer), 0, msg))
}

// The message DEC reads from FRAME.
function Read<T>(dec: (view: DataView, offset: number) => T, frame: Uint8Array): T {
  return dec(new DataView(frame.buffer, frame.byteOffset, frame.byteLength), 0)
}

describe('byte fields', () => {
  it('round-trips x2.RawMsg.data', () => {
    const f = Frame(x2.RawMsg_Encode, new x2.RawMsg(BYTES))
    expect(f.length).toBe(8 + BYTES.length)
    expect(Array.from(f.subarray(8))).toEqual(Array.from(BYTES))
    expect(Array.from(Read(x2.RawMsg_Decode, f).data)).toEqual(Array.from(BYTES))
  })

  it('round-trips x2.AvroMsg.data', () => {
    const id = new x2.SchemaId(new Uuid(new Uint8Array(16).fill(7)))
    const f = Frame(x2.AvroMsg_Encode, new x2.AvroMsg(id, BYTES))
    expect(f.length).toBe(24 + BYTES.length)
    expect(Array.from(Read(x2.AvroMsg_Decode, f).data)).toEqual(Array.from(BYTES))
  })

  it('round-trips x2.PbufMsg.data', () => {
    const id = new x2.SchemaId(new Uuid(new Uint8Array(16).fill(7)))
    const f = Frame(x2.PbufMsg_Encode, new x2.PbufMsg(id, BYTES))
    expect(f.length).toBe(24 + BYTES.length)
    expect(Array.from(Read(x2.PbufMsg_Decode, f).data)).toEqual(Array.from(BYTES))
  })

  it('round-trips x2.FileBlock.payload', () => {
    const f = Frame(x2.FileBlock_Encode, new x2.FileBlock(5n, BYTES))
    expect(f.length).toBe(16 + BYTES.length)
    const b = Read(x2.FileBlock_Decode, f)
    expect(b.offset).toBe(5n)
    expect(Array.from(b.payload)).toEqual(Array.from(BYTES))
  })

  it('round-trips x2.SchemaMsg.text', () => {
    const kind = new x2.Schemakind(x2.SchemakindEnum.protoset)
    const s = Read(x2.SchemaMsg_Decode, Frame(x2.SchemaMsg_Encode, new x2.SchemaMsg(kind, 'ams.Order', BYTES)))
    expect(s.name).toBe('ams.Order')
    expect(Array.from(s.text)).toEqual(Array.from(BYTES))
  })

  it('writes RawRecord bytes as they are and text as UTF-8', () => {
    expect(Array.from(Read(x2.RawMsg_Decode, RawRecord(BYTES)).data)).toEqual(Array.from(BYTES))
    expect(RawText(RawRecord('héllo'))).toBe('héllo')
  })

  it('hashes a schema text and its UTF-8 bytes to one id', () => {
    const text = 'gendb.msg  ctype:ams.Order'
    expect(GetSchemaId(1, 'ams.Order', new TextEncoder().encode(text))).toEqual(GetSchemaId(1, 'ams.Order', text))
  })

  it('reads a varlen of u8 as an index key of bytes', () => {
    const fld = { msgfield: 'x2.RawMsg/data', msgtype: x2.x2_Msgtype.RawMsg, arg: 'u8', offset: 8, width: 0, aux: 0 }
    expect(IndexfldBytesQ({ ...fld, fldtype: FldtypeEnum.varlen })).toBe(true)
    expect(IndexfldBytesQ({ ...fld, fldtype: FldtypeEnum.fixed, width: 1 })).toBe(false)
  })
})
