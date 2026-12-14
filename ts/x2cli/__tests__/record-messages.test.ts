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
// Source: ts/x2cli/__tests__/record-messages.test.ts
//

import * as x2 from '../../gen/x2_gen'
import * as algo from '../../gen/algo_gen'
import { describe, it, expect } from 'vitest'
import { EventTime, ReadStreamRecord, RecordMessages, StreamId_Read } from '../../lib_x2cli'

// Guards the walk over a record of several messages, decoded by the real carrier decoder

const SEQ_NONE = 0xffffffffffffffffn
const STREAM = StreamId_Read('x.7')!.value

// Encode a Txnmsg of NMSG copies of one UpdateMetricMsg at OFFSET, with the
// given positions; patch and return the total frame length
function txnFrame(
  view: DataView,
  offset: number,
  nmsg: number,
  partSeq: bigint,
  streamSeq: bigint,
  laneSeq: bigint
): number {
  const msg = new x2.Txnmsg(
    new x2.StreamId(STREAM),
    partSeq,
    streamSeq,
    laneSeq,
    0,
    0,
    new algo.UnTime(0n),
    new algo.UnTime(0n),
    nmsg
  )
  x2.Txnmsg_Encode(view, offset, msg)
  let total = x2.Txnmsg.size()
  for (let i = 0; i < nmsg; i++) {
    total += x2.UpdateMetricMsg_Encode(view, offset + total, new x2.UpdateMetricMsg())
  }
  view.setUint32(offset + 4, total, true)
  return total
}

describe('RecordMessages over a decoded record', () => {
  it('files each message at its own position and keeps an absent axis absent', () => {
    const buf = new Uint8Array(1024)
    const view = new DataView(buf.buffer)
    const end = txnFrame(view, 0, 2, 10n, 5n, SEQ_NONE)
    const rec = ReadStreamRecord(view, 0, x2.x2_Msgtype.Txnmsg)!
    const messages = RecordMessages(view, rec, end)
    expect(messages.length).toBe(2)
    expect(messages.map((m) => m.rec.part_seq)).toEqual([10n, 11n])
    expect(messages.map((m) => m.rec.stream_seq)).toEqual([5n, 6n])
    for (const m of messages) {
      expect(BigInt.asUintN(64, m.rec.lane_seq)).toBe(SEQ_NONE)
    }
  })

  it('stops at a message whose length word runs past the record', () => {
    const buf = new Uint8Array(1024)
    const view = new DataView(buf.buffer)
    const end = txnFrame(view, 0, 2, 10n, 5n, SEQ_NONE)
    const second = x2.Txnmsg.size() + x2.UpdateMetricMsg.size()
    view.setUint32(second + 4, 4096, true)
    const rec = ReadStreamRecord(view, 0, x2.x2_Msgtype.Txnmsg)!
    const messages = RecordMessages(view, rec, end)
    expect(messages.length).toBe(1)
    expect(messages[0].rec.part_seq).toBe(10n)
  })

  // Encode a record published at 77 of a keyed message dated 1000 and a bare one,
  // and check that EventTime reads 1000 and the publish time, and the record keeps 77.
  it('gives each message its own event time, else the publish time', () => {
    const buf = new Uint8Array(1024)
    const view = new DataView(buf.buffer)
    const enc = (f: (v: DataView, o: number) => number): Uint8Array => {
      const scratch = new Uint8Array(256)
      return scratch.slice(0, f(new DataView(scratch.buffer), 0))
    }
    const raw = enc((v, o) => x2.RawMsg_Encode(v, o, new x2.RawMsg(new Uint8Array([120]))))
    const dated = enc((v, o) => x2.EventTimeMsg_Encode(v, o, new x2.EventTimeMsg(new algo.UnTime(1000n), raw)))
    const keyed = enc((v, o) => x2.KeyedMsg_Encode(v, o, new x2.KeyedMsg(new algo.UnTime(0n), new x2.KeyedFlags(), 'k', dated)))
    const msg = new x2.Txnmsg(new x2.StreamId(STREAM), 10n, 5n, SEQ_NONE, 0, 0, new algo.UnTime(77n), new algo.UnTime(88n), 2)
    x2.Txnmsg_Encode(view, 0, msg)
    let end = x2.Txnmsg.size()
    buf.set(keyed, end)
    end += keyed.length
    buf.set(raw, end)
    end += raw.length
    view.setUint32(4, end, true)
    const rec = ReadStreamRecord(view, 0, x2.x2_Msgtype.Txnmsg)!
    const messages = RecordMessages(view, rec, end)
    expect(messages.map((m) => EventTime(view, m.rec.payload_start, m.end, m.rec.timestamp_ns))).toEqual([1000n, 77n])
    expect(messages.map((m) => m.rec.timestamp_ns)).toEqual([77n, 77n])
  })
})
