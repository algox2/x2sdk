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
import { ReadStreamRecord, RecordMessages, StreamId_Read } from '../../lib_x2cli'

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
})
