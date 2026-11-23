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
// Source: ts/x2cli/__tests__/requestid.test.ts
//

import { describe, it, expect } from 'vitest'
import * as x2 from '../../gen/x2_gen'
import { nextRequestId, WsSendFetch, WsSendOpenStream, WsSendWatch } from '../../lib_x2cli'

// Guards RequestId minting: each id owns its proc_id. The generated
// RequestId constructor stores the ProcId argument by reference, so minting
// from one shared origin object would let a single mutation of any minted
// id retroactively rewrite the origin stamped on every queued and future
// outbound message.

describe('nextRequestId', () => {
  it('a minted id owns its proc_id: mutating it leaves later ids untouched', () => {
    const a = nextRequestId()
    const origin = a.proc_id.value
    a.proc_id.nodeidx = 7
    const b = nextRequestId()
    expect(b.proc_id).not.toBe(a.proc_id)
    expect(b.proc_id.value).toBe(origin)
  })
})

// The request id on the wire, for the encoders that default it.
function sentRequestId(frame: Uint8Array): bigint {
  const view = new DataView(frame.buffer, frame.byteOffset, frame.byteLength)
  const type = view.getUint32(0, true)
  let ret = BigInt(-1)
  if (type === x2.x2_Msgtype.UGFetchMsg) {
    ret = x2.UGFetchMsg_Decode(view, 0).request_id.value
  } else if (type === x2.x2_Msgtype.UGOpenStreamMsg) {
    ret = x2.UGOpenStreamMsg_Decode(view, 0).request_id.value
  } else if (type === x2.x2_Msgtype.UGWatchMsg) {
    ret = x2.UGWatchMsg_Decode(view, 0).request_id.value
  }
  return ret
}

// A defaulted request id must come from the shared generator. x2ui matches
// every reply — GUOpenStreamResponseMsg, GUErrorMsg, GUAckMsg — on the id's
// value alone, so an encoder defaulting to the generated RequestId
// constructor would stamp that constructor's value on every send it defaults,
// and one message's error reply would be attributed to another's request.
// The generator's position before and after the sends is what says the ids
// came from it: a value outside that window was minted by something else, and
// a window that did not advance once per send says a send skipped it.
describe('defaulted request ids', () => {
  it('every defaulted send draws its id from the shared generator', () => {
    const ids: bigint[] = []
    const sink = {
      send: (data: Uint8Array) => {
        ids.push(sentRequestId(data.slice()))
      },
    }
    const stream_id = new x2.StreamId(BigInt(1))
    const before = nextRequestId().value
    WsSendOpenStream(sink, '/a/b')
    WsSendFetch(sink, stream_id, BigInt(0), BigInt(10))
    WsSendFetch(sink, stream_id, BigInt(10), BigInt(20))
    WsSendOpenStream(sink, '/c/d')
    WsSendWatch(sink, x2.WatchverbEnum.add, x2.WatchtypeEnum.eof, '/c/d')
    const after = nextRequestId().value
    expect(ids.length).toBe(5)
    expect(new Set(ids).size).toBe(5)
    for (const id of ids) {
      expect(id > before && id < after).toBe(true)
    }
    expect(after - before).toBe(BigInt(6))
  })
})
