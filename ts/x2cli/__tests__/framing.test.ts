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
// Source: ts/x2cli/__tests__/framing.test.ts
//

// Framing correctness under load: frames chopped at arbitrary byte boundaries
// decode exactly once, in order; the 50%-watermark compaction keeps
// in_start/in_end consistent; a corrupt wire length is connection-fatal
// instead of spinning the drain loop forever.
import { describe, it, expect } from 'vitest'
import * as x2 from '../../gen/x2_gen'
import { processFrames, WsSendPub, ws_sendbuf, nextRequestId, type FrameState } from '../../lib_x2cli'

// A synthetic frame: (type,length) header plus a 4-byte seq payload padded to
// `payloadLen`. processFrames reads the header and holds a known type's
// length to its fixed size, so the synthetic frames carry a type no
// generated class names (9999) — only the 8-byte header minimum applies.
function makeFrame(seq: number, payloadLen: number): Uint8Array {
  const len = 8 + payloadLen
  const buf = new Uint8Array(len)
  const view = new DataView(buf.buffer)
  view.setUint32(0, 9999, true)
  view.setUint32(4, len, true)
  view.setUint32(8, seq, true)
  return buf
}

function newState(max = 4096): FrameState {
  return { in_buf: new Uint8Array(max), in_max: max, in_start: 0, in_end: 0 }
}

// Mimics WsFrame: append the read into the buffer, then drain complete frames.
function feed(state: FrameState, seqs: number[], bytes: Uint8Array): number {
  state.in_buf.set(bytes, state.in_end)
  state.in_end += bytes.length
  return processFrames(state, (view, start, _type, _length) => {
    seqs.push(view.getUint32(start + 8, true))
  })
}

describe('processFrames', () => {
  it('buffers a frame split across two reads and dispatches it once', () => {
    const state = newState()
    const seqs: number[] = []
    const frame = makeFrame(7, 16)
    expect(feed(state, seqs, frame.subarray(0, 10))).toBe(0)
    expect(seqs).toEqual([])
    expect(feed(state, seqs, frame.subarray(10))).toBe(1)
    expect(seqs).toEqual([7])
  })

  it('dispatches multiple frames from one read, in order', () => {
    const state = newState()
    const seqs: number[] = []
    const bytes = new Uint8Array([...makeFrame(1, 4), ...makeFrame(2, 12), ...makeFrame(3, 8)])
    expect(feed(state, seqs, bytes)).toBe(3)
    expect(seqs).toEqual([1, 2, 3])
  })

  it('decodes N frames exactly once, in order, at every chop boundary', () => {
    // 200 frames of varying size streamed in reads of 1..17 bytes over a
    // small buffer, so the watermark compaction runs many times mid-frame.
    const frames: number[] = []
    let stream = new Uint8Array(0)
    for (let i = 0; i < 200; i++) {
      const f = makeFrame(i, 4 + (i % 29))
      const next = new Uint8Array(stream.length + f.length)
      next.set(stream, 0)
      next.set(f, stream.length)
      stream = next
      frames.push(i)
    }
    const state = newState(256)
    const seqs: number[] = []
    let pos = 0
    let chop = 1
    while (pos < stream.length) {
      const n = Math.min(chop, stream.length - pos)
      feed(state, seqs, stream.subarray(pos, pos + n))
      pos += n
      chop = (chop % 17) + 1
    }
    expect(seqs).toEqual(frames)
    expect(state.in_start).toBe(state.in_end)
  })

  it('compacts at the 50% watermark and keeps the pending tail intact', () => {
    const state = newState(64)
    const seqs: number[] = []
    // One complete frame past the watermark, then a partial frame behind it.
    feed(state, seqs, makeFrame(1, 28))
    expect(seqs).toEqual([1])
    expect(state.in_start).toBe(0) // 36 >= 64/2 → compacted
    const tail = makeFrame(2, 8)
    feed(state, seqs, tail.subarray(0, 9))
    expect(feed(state, seqs, tail.subarray(9))).toBe(1)
    expect(seqs).toEqual([1, 2])
  })

  it('drains a receive buffer that is a view at a nonzero byteOffset', () => {
    // The receive buffer need not start at its ArrayBuffer's origin — a caller
    // may carve it out of a larger allocation. Frame reads must be relative to
    // the view, not to the underlying buffer.
    const backing = new ArrayBuffer(4096 + 64)
    const state: FrameState = { in_buf: new Uint8Array(backing, 64, 4096), in_max: 4096, in_start: 0, in_end: 0 }
    const seqs: number[] = []
    expect(feed(state, seqs, makeFrame(5, 12))).toBe(1)
    expect(seqs).toEqual([5])
  })

  it('throws on a zero wire length instead of spinning', () => {
    const state = newState()
    const bad = new Uint8Array(8)
    new DataView(bad.buffer).setUint32(4, 0, true)
    expect(() => feed(state, [], bad)).toThrow(/framing desync/)
  })

  it('throws on a sub-header wire length', () => {
    const state = newState()
    const bad = new Uint8Array(8)
    new DataView(bad.buffer).setUint32(4, 7, true)
    expect(() => feed(state, [], bad)).toThrow(/framing desync/)
  })

  it('throws on a wire length beyond the receive buffer', () => {
    const state = newState(1024)
    const bad = new Uint8Array(8)
    new DataView(bad.buffer).setUint32(4, 1025, true)
    expect(() => feed(state, [], bad)).toThrow(/framing desync/)
  })

  it('throws on a frame shorter than the fixed size of the message its type names', () => {
    // A Seqmsg frame declaring fewer bytes than x2.Seqmsg's fixed portion
    // would decode its tail fields out of the next frame; it is rejected on
    // the same path as the sub-header and over-max lengths.
    const state = newState()
    const short = x2.Seqmsg.size() - 4
    const bad = new Uint8Array(short)
    const view = new DataView(bad.buffer)
    view.setUint32(0, x2.x2_Msgtype.Seqmsg, true)
    view.setUint32(4, short, true)
    expect(() => feed(state, [], bad)).toThrow(/framing desync/)
  })

  it('accepts a frame exactly at the fixed size of the message its type names', () => {
    const state = newState()
    const len = x2.Seqmsg.size()
    const frame = new Uint8Array(len)
    const view = new DataView(frame.buffer)
    view.setUint32(0, x2.x2_Msgtype.Seqmsg, true)
    view.setUint32(4, len, true)
    let n_dispatched = 0
    state.in_buf.set(frame, state.in_end)
    state.in_end += frame.length
    n_dispatched = processFrames(state, () => {})
    expect(n_dispatched).toBe(1)
  })

  it('hands the handler a view that ends at the frame end', () => {
    // Two frames arrive in one read; the first frame's handler must not be
    // able to read into the second — a decode that runs past its frame throws
    // instead of returning the successor's bytes as field values.
    const state = newState()
    const first = makeFrame(1, 4)
    const bytes = new Uint8Array([...first, ...makeFrame(2, 4)])
    const ends: number[] = []
    state.in_buf.set(bytes, state.in_end)
    state.in_end += bytes.length
    processFrames(state, (view, start, _type, length) => {
      ends.push(view.byteLength)
      view.getUint32(start + length - 4, true) // the frame's last word is readable
      expect(() => view.getUint32(start + length, true)).toThrow(RangeError)
    })
    expect(ends).toEqual([first.length, first.length * 2])
  })
})

describe('WsSendPub size guard', () => {
  it('rejects a record that cannot fit the send buffer with the header', () => {
    const sink = { send: () => {} }
    const record = new Uint8Array(ws_sendbuf.length)
    const oversized = () => WsSendPub(sink, nextRequestId(), new x2.StreamId(BigInt(1)), record)
    expect(oversized).toThrow(RangeError)
    expect(oversized).toThrow(/UGPubMsg_Encode: record does not fit/)
  })

  it('accepts a record that fits', () => {
    let sent: Uint8Array | null = null
    const sink = {
      send: (data: Uint8Array) => {
        sent = data.slice()
      },
    }
    const record = new Uint8Array(1024)
    WsSendPub(sink, nextRequestId(), new x2.StreamId(BigInt(1)), record)
    expect(sent).not.toBeNull()
    expect(new DataView(sent!.buffer).getUint32(4, true)).toBe(sent!.length)
  })
})
