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
// Source: ts/x2cli/__tests__/wire-send.test.ts
//

// The lib_x2cli outbound encoders, round-tripped through the generated
// decoders: each frame's type tag, declared length and field content are the
// client side of the wire contract, and a drifted encoder fails here before it
// fails against a live gateway. Also pins ReadStreamRecord's legacy Seqmsg
// carrier, which no live path exercises anymore.
import { describe, it, expect } from 'vitest'
import * as x2 from '../../gen/x2_gen'
import * as ams from '../../gen/ams_gen'
import * as algo from '../../gen/algo_gen'
import {
  WsSendAuthToken,
  WsSendAuthAnon,
  WsSendQueryIndexRec,
  WsSendQueryRange,
  WsSendBoostMetric,
  WsSendFlushMetric,
  BOOST_METRIC_ID_MAX,
  SUBSCRIBE_METRIC_ID_MAX,
  requestIdGen,
  RequestIdGen,
  FETCH_INF,
  WsSendCmd,
  WsSendConnect,
  WsSendHb,
  WsSendSubscribeMetricId,
  WsSendSubscribeMetricRegx,
  WsSendWatch,
  WsSendSetWatchRate,
  WsSendEndRequest,
  WsSendFetch,
  WsSendPub,
  FetchHdronly,
  ReadStreamRecord,
  RecordSeq,
  StreamAxisOf,
  nextRequestId,
  StreamId_Read,
  processFrames,
  MsgtypeMismatch,
  type FrameState,
} from '../../lib_x2cli'

// Captures each sent frame as its own copy — the encoders reuse ws_sendbuf.
function sink(): { frames: Uint8Array[]; send: (data: Uint8Array) => void } {
  const frames: Uint8Array[] = []
  return { frames, send: (data: Uint8Array) => frames.push(data.slice()) }
}

function frameView(frame: Uint8Array): { view: DataView; type: number; length: number } {
  const view = new DataView(frame.buffer, frame.byteOffset, frame.byteLength)
  return { view, type: view.getUint32(0, true), length: view.getUint32(4, true) }
}

describe('outbound encoders', () => {
  // The gateway's OAUTHBEARER reader (cpp/x2gw/sasl.cpp) skips everything up
  // to the first 0x01, then reads key=value pairs until an empty one, and
  // takes the token from the `auth` pair after a literal "Bearer ". The whole
  // payload is compared against one literal rather than picked apart, because
  // the separators are the part that can go wrong and none of them is visible
  // in a rendered string. Splitting on 0x01 does not distinguish the closing
  // empty pair from a payload that merely ends in a separator — both yield a
  // trailing '' — so a structural check of the pieces passes on an encoder
  // missing the final terminator, which is how this assertion was first
  // written and what a deliberately broken encoder revealed.
  it('WsSendAuthToken encodes SASL OAUTHBEARER in RFC 7628 framing', () => {
    const s = sink()
    WsSendAuthToken(s, 'abc.se=cret') // a secret may hold '='
    const { view, type, length } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGAuthMsg)
    expect(length).toBe(s.frames[0].length)
    const msg = x2.UGAuthMsg_Decode(view, 0)
    expect(msg.mechanism).toBe('oauthbearer')
    expect(msg.data).toBe('n,,\x01auth=Bearer abc.se=cret\x01\x01')
  })

  it('WsSendCmd carries the request id, an empty default target, and the payload', () => {
    const s = sink()
    const rid = nextRequestId()
    WsSendCmd(s, rid, 'metric %')
    const { view, type } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGCmdMsg)
    const msg = x2.UGCmdMsg_Decode(view, 0)
    expect(msg.request_id.value).toBe(rid.value)
    expect(msg.target_proc.value).toBe(new ams.ProcId().value) // gateway picks the serving proc
    expect(msg.payload).toBe('metric %')
  })

  it('WsSendConnect asks for heartbeats claiming no signature and no fsid', () => {
    const s = sink()
    WsSendConnect(s)
    const { view, type } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGConnectMsg)
    const msg = x2.UGConnectMsg_Decode(view, 0)
    expect(msg.heartbeat).toBe(1)
    // Both travel as fixed digests, so claiming neither is the zero value: the
    // gateway skips its signature check on a null signature and reads a null
    // fsid as naming no cluster.
    expect(msg.signature.signature.every((b) => b === 0)).toBe(true)
    expect(msg.fsid.value.every((b) => b === 0)).toBe(true)
    // 0 asks for no deadline of its own, so the gateway's default stands
    expect(msg.hbtimeout).toBe(0)
  })

  it('WsSendConnect carries the idle-drop deadline it was given', () => {
    const s = sink()
    WsSendConnect(s, 1, 45)
    const { view } = frameView(s.frames[0])
    expect(x2.UGConnectMsg_Decode(view, 0).hbtimeout).toBe(45)
  })

  it('WsSendHb sends a bare HbMsg of exactly its fixed size', () => {
    const s = sink()
    WsSendHb(s)
    const { type, length } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.HbMsg)
    expect(length).toBe(x2.HbMsg.size())
  })

  it('WsSendSubscribeMetricRegx defaults to every metric, streaming', () => {
    const s = sink()
    WsSendSubscribeMetricRegx(s)
    const { view, type } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGSubscribeMetricRegxMsg)
    const msg = x2.UGSubscribeMetricRegxMsg_Decode(view, 0)
    expect(msg.metric_regx).toBe('%')
    expect(msg.catalog).toBe(false)
    // a catalog asks for the definitions alone
    WsSendSubscribeMetricRegx(s, nextRequestId(), '%', false, true)
    expect(x2.UGSubscribeMetricRegxMsg_Decode(frameView(s.frames[1]).view, 0).catalog).toBe(true)
  })

  it('WsSendSubscribeMetricId carries the subscription, the direction and the ids as a run of MetricId', () => {
    const s = sink()
    const rid = nextRequestId()
    const id = (proc: number, index: number) => {
      const p = new ams.ProcId()
      p.value = proc
      return new x2.MetricId(p, index)
    }
    WsSendSubscribeMetricId(s, rid, true, [id(3, 5), id(3, 6)])
    const { view, type, length } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGSubscribeMetricIdMsg)
    const msg = x2.UGSubscribeMetricIdMsg_Decode(view, 0)
    expect(msg.request_id.value).toBe(rid.value)
    expect(msg.add).toBe(true)
    expect(length).toBe(x2.UGSubscribeMetricIdMsg.size() + 2 * x2.MetricId.size())
    const ids = new DataView(msg.metric_id.buffer, msg.metric_id.byteOffset, msg.metric_id.byteLength)
    expect(x2.MetricId_Decode(ids, 0).index).toBe(5)
    expect(x2.MetricId_Decode(ids, x2.MetricId.size()).proc_id.value).toBe(3)
    expect(x2.MetricId_Decode(ids, x2.MetricId.size()).index).toBe(6)
  })

  it('WsSendPub wraps the record bytes and stamps the x2write origin', () => {
    const s = sink()
    const rid = nextRequestId()
    const record = new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8])
    WsSendPub(s, rid, StreamId_Read('1.2.3')!, record)
    const { view, type, length } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGPubMsg)
    // the length word covers the header and the record behind it
    expect(length).toBe(x2.UGPubMsg.size() + record.length)
    expect(length).toBe(s.frames[0].length)
    const msg = x2.UGPubMsg_Decode(view, 0)
    expect(msg.request_id.value).toBe(rid.value)
    expect(msg.from.proctype.value).toBe(ams.ProctypeEnum.x2write)
    expect(Array.from(msg.record)).toEqual([1, 2, 3, 4, 5, 6, 7, 8])
  })
})

describe('ReadStreamRecord', () => {
  it('reads the legacy Seqmsg carrier: its one position on every axis, timestamp, payload', () => {
    const buf = new Uint8Array(256)
    const view = new DataView(buf.buffer)
    const msg = new x2.Seqmsg(StreamId_Read('1.2.3')!, 42n, new ams.ProcId(), new algo.UnTime(777n))
    x2.Seqmsg_Encode(view, 0, msg)
    const rec = ReadStreamRecord(view, 0, x2.x2_Msgtype.Seqmsg)!
    // The carrier names one position and no axis for it, so RecordSeq answers
    // 42 whichever axis the reader opened.
    expect([rec.part_seq, rec.stream_seq, rec.lane_seq]).toEqual([42n, 42n, 42n])
    expect(rec.timestamp_ns).toBe(777n)
    expect(rec.payload_start).toBe(x2.Seqmsg.size())
    expect(rec.stream).toBe(StreamId_Read('1.2.3')!.value) // Seqmsg keeps the lane
  })

  it('the Txnmsg carrier keeps all three positions, strips the lane, offsets the payload', () => {
    const buf = new Uint8Array(256)
    const view = new DataView(buf.buffer)
    const OFF = 16 // a carrier decoded mid-buffer keeps offsets relative
    const msg = new x2.Txnmsg(StreamId_Read('1.2.3')!, 7n, 9n, 4n, 0, 0, new algo.UnTime(5n), new algo.UnTime(0n))
    x2.Txnmsg_Encode(view, OFF, msg)
    const rec = ReadStreamRecord(view, OFF, x2.x2_Msgtype.Txnmsg)!
    // The three are independent numbers for one record; none is preferred.
    expect(rec.part_seq).toBe(7n)
    expect(rec.stream_seq).toBe(9n)
    expect(rec.lane_seq).toBe(4n)
    expect(rec.stream).toBe(StreamId_Read('1.2')!.value) // StreamOf: lane stripped
    expect(rec.payload_start).toBe(OFF + x2.Txnmsg.size())
  })

  it('a non-carrier type reads as null, not a fabricated record', () => {
    const view = new DataView(new ArrayBuffer(64))
    expect(ReadStreamRecord(view, 0, x2.x2_Msgtype.HbMsg)).toBeNull()
  })
})

// A fetch names [beg,end) in the coordinate of the stream it addresses, so the
// axis a reader opened decides which of a record's three positions places it.
// Reading stream_seq unconditionally is what emptied the lane panel.
describe('StreamAxisOf', () => {
  it('an id naming a lane addresses the lane axis', () => {
    expect(StreamAxisOf(StreamId_Read('0.1.2')!)).toBe('lane')
    expect(StreamAxisOf(StreamId_Read('x.x.0')!)).toBe('lane')
  })

  it('an id naming a partition and no stream within it addresses the partition', () => {
    expect(StreamAxisOf(StreamId_Read('0')!)).toBe('part')
    expect(StreamAxisOf(StreamId_Read('3')!)).toBe('part')
  })

  it('a stream inside a partition, or on none, addresses the stream axis', () => {
    expect(StreamAxisOf(StreamId_Read('0.7')!)).toBe('stream')
    expect(StreamAxisOf(StreamId_Read('x.7')!)).toBe('stream')
  })

  it('the null id addresses the stream axis', () => {
    expect(StreamAxisOf(new x2.StreamId())).toBe('stream')
  })
})

describe('RecordSeq', () => {
  // The lane case as the cluster delivers it: on a lane every record's
  // stream_seq is absent (SeqNone, all-ones), and only lane_seq counts 0,1,2.
  const SEQ_NONE = (1n << 64n) - 1n
  const laneRec = {
    stream: 0n,
    lane: 1,
    part_seq: 2283n,
    stream_seq: SEQ_NONE,
    lane_seq: 1n,
    timestamp_ns: 0n,
    payload_start: 0,
    nmsg: 1,
    src: 0,
    epoch: 0,
    seq_time_ns: 0n,
  }

  it('a lane read reads lane_seq, not the absent stream_seq', () => {
    expect(RecordSeq(laneRec, StreamId_Read('0.x.1')!)).toBe(1n)
  })

  it('a partition read reads part_seq, which diverges from stream_seq past the head', () => {
    expect(RecordSeq(laneRec, StreamId_Read('0')!)).toBe(2283n)
  })

  it('a stream read reads stream_seq', () => {
    expect(RecordSeq({ ...laneRec, stream_seq: 52n }, StreamId_Read('0.7')!)).toBe(52n)
  })
})

// The watch, the rate and the fetch options — the client half of the gateway's
// standing requests. Each encoder round-trips through the generated decoder;
// the flags word additionally pins that a fetch option actually reaches the
// wire, since the old encoder dropped it.
describe('watch, rate and fetch flags', () => {
  it('WsSendWatch carries the verb, the kind, the level, the path and the id', () => {
    const s = sink()
    const rid = nextRequestId()
    WsSendWatch(s, x2.WatchverbEnum.add, x2.WatchtypeEnum.eof, '/public/orders', rid, 2)
    const { view, type, length } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGWatchMsg)
    expect(length).toBe(s.frames[0].length)
    const msg = x2.UGWatchMsg_Decode(view, 0)
    expect(msg.request_id.value).toBe(rid.value)
    expect(msg.verb.value).toBe(x2.WatchverbEnum.add)
    expect(msg.watchtype.value).toBe(x2.WatchtypeEnum.eof)
    expect(msg.acklevel).toBe(2)
    expect(msg.path).toBe('/public/orders')
  })

  it('WsSendWatch defaults to the live edge, and a del names the path it takes out', () => {
    const s = sink()
    const rid = nextRequestId()
    WsSendWatch(s, x2.WatchverbEnum.del, x2.WatchtypeEnum.member, '/sys/txn', rid)
    const msg = x2.UGWatchMsg_Decode(frameView(s.frames[0]).view, 0)
    expect(msg.verb.value).toBe(x2.WatchverbEnum.del)
    expect(msg.watchtype.value).toBe(x2.WatchtypeEnum.member)
    expect(msg.acklevel).toBe(0)
    expect(msg.path).toBe('/sys/txn')
  })

  it('WsSendSetWatchRate carries the rate', () => {
    const s = sink()
    WsSendSetWatchRate(s, 250)
    const { view, type, length } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGSetWatchRateMsg)
    expect(length).toBe(x2.UGSetWatchRateMsg.size())
    expect(x2.UGSetWatchRateMsg_Decode(view, 0).max_rate).toBe(250)
  })

  it('WsSendEndRequest names the request and carries the reason', () => {
    const s = sink()
    const rid = nextRequestId()
    WsSendEndRequest(s, rid, 'widget unmounted')
    const { view, type } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGEndRequestMsg)
    const msg = x2.UGEndRequestMsg_Decode(view, 0)
    expect(msg.request_id.value).toBe(rid.value)
    expect(msg.text).toBe('widget unmounted')
  })

  it('WsSendFetch defaults to a zero flags word', () => {
    const s = sink()
    WsSendFetch(s, StreamId_Read('1.2')!, BigInt(0), BigInt(10))
    const msg = x2.UGFetchMsg_Decode(frameView(s.frames[0]).view, 0)
    expect(msg.flags.value).toBe(0)
  })

  it('WsSendFetch carries hdronly and acklevel to the wire', () => {
    const s = sink()
    const flags = FetchHdronly()
    flags.acklevel = 2
    WsSendFetch(s, StreamId_Read('1.2')!, BigInt(0), BigInt(10), nextRequestId(), flags)
    const msg = x2.UGFetchMsg_Decode(frameView(s.frames[0]).view, 0)
    expect(msg.flags.hdronly).toBe(true)
    expect(msg.flags.acklevel).toBe(2)
  })
})

// The de-chunker's per-type minimum length table is built by splitting
// ams.MsgHeader_type_Enum names ("x2_GUAckMsg") into namespace and class and
// reading the generated class's size(). A renamed enum or namespace silently
// degrades that type to the 8-byte header minimum, and a short frame of the
// type then reaches its decoder instead of desyncing the connection — so pin
// that known types resolve to their true fixed sizes.
describe('frame_min_length resolution', () => {
  function stateWith(type: number, declared: number): FrameState {
    const in_buf = new Uint8Array(256)
    const view = new DataView(in_buf.buffer)
    view.setUint32(0, type, true)
    view.setUint32(4, declared, true)
    // in_end covers exactly this frame's declared bytes, so the loop stops
    // after it instead of misreading the zeroed tail as a next frame
    return { in_buf, in_max: in_buf.length, in_start: 0, in_end: Math.max(declared, 8) }
  }

  it('a frame declaring less than its type fixed size is desync, not a short decode', () => {
    // GUAckMsg declaring 12 bytes against its 62-byte layout, a truncated ack.
    expect(() => processFrames(stateWith(x2.x2_Msgtype.GUAckMsg, 12), () => {})).toThrow(/framing desync/)
    expect(() => processFrames(stateWith(x2.x2_Msgtype.Txnmsg, x2.Txnmsg.size() - 1), () => {})).toThrow(
      /framing desync/
    )
  })

  it('a frame declaring exactly its fixed size passes the gate', () => {
    const handled: number[] = []
    processFrames(stateWith(x2.x2_Msgtype.HbMsg, x2.HbMsg.size()), (_v, _s, type) => handled.push(type))
    expect(handled).toEqual([x2.x2_Msgtype.HbMsg])
  })

  it('an unknown type falls back to the 8-byte header minimum', () => {
    expect(() => processFrames(stateWith(0x7fffffff, 4), () => {})).toThrow(/framing desync/)
    const handled: number[] = []
    processFrames(stateWith(0x7fffffff, 8), (_v, _s, type) => handled.push(type))
    expect(handled).toEqual([0x7fffffff])
  })
})

describe('a peer of another vintage is named, not mistaken for a corrupt stream', () => {
  it('says nothing when the peer spells every message as this bundle does', () => {
    const peer = new Map([
      [x2.x2_Msgtype.GUMemberMsg, x2.GUMemberMsg.size()],
      [x2.x2_Msgtype.HbMsg, x2.HbMsg.size()],
    ])
    expect(MsgtypeMismatch(peer)).toEqual([])
  })

  // A message that gained a field is one byte longer in every build after it, so
  // a gateway predating the field declares the shorter form and means it.
  it('names the type and both lengths when they disagree', () => {
    const older = x2.GUMemberMsg.size() - 1
    const peer = new Map([[x2.x2_Msgtype.GUMemberMsg, older]])
    expect(MsgtypeMismatch(peer)).toEqual([
      { type: x2.x2_Msgtype.GUMemberMsg, mine: x2.GUMemberMsg.size(), theirs: older },
    ])
  })

  it('ignores a type the peer never declared, which this connection will not carry', () => {
    expect(MsgtypeMismatch(new Map())).toEqual([])
  })
})

describe('WsSendPub inner records', () => {
  // The terminal publishes its window size as a typed record, which rides
  // whole at the end of the UGPubMsg.
  it('frames an inner TtyWinszMsg at the end of the UGPubMsg', () => {
    const s = sink()
    const scratch = new Uint8Array(64)
    const recLength = x2.TtyWinszMsg_Encode(new DataView(scratch.buffer), 0, new x2.TtyWinszMsg(41, 133))
    WsSendPub(s, nextRequestId(), new x2.StreamId(BigInt(7)), scratch.subarray(0, recLength))
    const { type, length } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGPubMsg)
    const inner = frameView(s.frames[0].subarray(length - recLength))
    expect(inner.type).toBe(x2.x2_Msgtype.TtyWinszMsg)
    expect(inner.length).toBe(recLength)
    expect(inner.view.getUint16(8, true)).toBe(41)
    expect(inner.view.getUint16(10, true)).toBe(133)
  })
})

describe('auth, index reads and metric boost', () => {
  // An empty mechanism keeps the connection's pre-authenticated identity; PLAIN
  // with empty fields is a different message, which the gateway refuses.
  it('WsSendAuthAnon sends a UGAuthMsg with no mechanism and no data', () => {
    const s = sink()
    WsSendAuthAnon(s)
    const { view, type, length } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGAuthMsg)
    expect(length).toBe(s.frames[0].length)
    const msg = x2.UGAuthMsg_Decode(view, 0)
    expect(msg.mechanism).toBe('')
    expect(msg.data).toBe('')
  })

  it('WsSendQueryIndexRec carries the stream, the index, the window and the key', () => {
    const s = sink()
    const rid = nextRequestId()
    WsSendQueryIndexRec(s, rid, StreamId_Read('1.2')!, 'by_user', 7n, 10n, 3n, 99n, 'alice')
    const { view, type, length } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGQueryIndexRecMsg)
    expect(length).toBe(s.frames[0].length)
    const msg = x2.UGQueryIndexRecMsg_Decode(view, 0)
    expect(msg.request_id.value).toBe(rid.value)
    expect(msg.stream_id.value).toBe(StreamId_Read('1.2')!.value)
    expect([msg.index, msg.id, msg.lastn, msg.start, msg.end, msg.key]).toEqual(['by_user', 7n, 10n, 3n, 99n, 'alice'])
    // a deleted key reads as absent, never as its tombstone
    expect(msg.tomb).toBe(false)
  })

  // A time window goes in the time message, and only a time window does.
  it('WsSendQueryIndexRec sends a time window as UGQueryIndexTimeMsg', () => {
    const s = sink()
    WsSendQueryIndexRec(s, nextRequestId(), StreamId_Read('1.2')!, '1s', 0n, 0n, 0n, 0n, 'gb.freq', 5n, 9n)
    const { view, type } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGQueryIndexTimeMsg)
    const msg = x2.UGQueryIndexTimeMsg_Decode(view, 0)
    expect([msg.tbeg.value, msg.tend.value, msg.lastn, msg.key]).toEqual([5n, 9n, 0n, 'gb.freq'])
  })

  it('WsSendQueryRange carries the page size, the direction and both bounds as two x2.Key', () => {
    const s = sink()
    const rid = nextRequestId()
    WsSendQueryRange(s, rid, StreamId_Read('1.2')!, '', 50, true, 'apple', 'mango')
    const { view, type } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGQueryRangeMsg)
    const msg = x2.UGQueryRangeMsg_Decode(view, 0)
    expect(msg.request_id.value).toBe(rid.value)
    expect([msg.index, msg.max_key, msg.rev]).toEqual(['', 50, true])
    const bound = new DataView(msg.bound.buffer, msg.bound.byteOffset, msg.bound.byteLength)
    const begLength = bound.getUint32(4, true)
    expect(x2.Key_Decode(bound, 0).key).toBe('apple')
    expect(x2.Key_Decode(bound, begLength).key).toBe('mango')
    expect(begLength + bound.getUint32(begLength + 4, true)).toBe(msg.bound.length)
  })

  // The bound buffer is sized from the strings' length in UTF-16 units, so a
  // key of multibyte characters must still fit it.
  it('WsSendQueryRange encodes empty and multibyte bounds', () => {
    const s = sink()
    WsSendQueryRange(s, nextRequestId(), StreamId_Read('1.2')!, 'by_name', 1, false, '', 'żółw€')
    const msg = x2.UGQueryRangeMsg_Decode(frameView(s.frames[0]).view, 0)
    const bound = new DataView(msg.bound.buffer, msg.bound.byteOffset, msg.bound.byteLength)
    expect(x2.Key_Decode(bound, 0).key).toBe('')
    expect(x2.Key_Decode(bound, x2.Key.size()).key).toBe('żółw€')
  })

  it('WsSendBoostMetric carries the subscription, the multiplier and the ids as a run of MetricId', () => {
    const s = sink()
    const rid = nextRequestId()
    const proc = new ams.ProcId()
    proc.value = 9
    WsSendBoostMetric(s, rid, 4, [new x2.MetricId(proc, 11), new x2.MetricId(proc, 12)])
    const { view, type, length } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGBoostMetricMsg)
    expect(length).toBe(x2.UGBoostMetricMsg.size() + 2 * x2.MetricId.size())
    const msg = x2.UGBoostMetricMsg_Decode(view, 0)
    expect(msg.request_id.value).toBe(rid.value)
    expect(msg.mult).toBe(4)
    const ids = new DataView(msg.metric_id.buffer, msg.metric_id.byteOffset, msg.metric_id.byteLength)
    expect(x2.MetricId_Decode(ids, 0).index).toBe(11)
    expect(x2.MetricId_Decode(ids, x2.MetricId.size()).index).toBe(12)
    expect(x2.MetricId_Decode(ids, x2.MetricId.size()).proc_id.value).toBe(9)
  })

  it('WsSendBoostMetric with a multiplier of 1 and no ids is a bare header', () => {
    const s = sink()
    WsSendBoostMetric(s, nextRequestId(), 1, [])
    const { view, length } = frameView(s.frames[0])
    expect(length).toBe(x2.UGBoostMetricMsg.size())
    expect(x2.UGBoostMetricMsg_Decode(view, 0).mult).toBe(1)
  })

  it('WsSendFlushMetric names the node and the metric pattern under the request id', () => {
    const s = sink()
    const rid = nextRequestId()
    WsSendFlushMetric(s, rid, 'dev1.x2mon-0-0', 'x2txn.%')
    const { view, type, length } = frameView(s.frames[0])
    expect(type).toBe(x2.x2_Msgtype.UGFlushMetricMsg)
    expect(length).toBe(s.frames[0].length)
    const msg = x2.UGFlushMetricMsg_Decode(view, 0)
    expect(msg.request_id.value).toBe(rid.value)
    expect(msg.x2node).toBe('dev1.x2mon-0-0')
    expect(msg.metric_regx).toBe('x2txn.%')
  })

  // The caps are what the gateway accepts in one request, so a request at the
  // cap has to encode whole into the shared send buffer.
  it('a subscribe and a boost at their id caps encode every id', () => {
    const proc = new ams.ProcId()
    const ids = (n: number) => Array.from({ length: n }, (_, i) => new x2.MetricId(proc, i))
    const s = sink()
    WsSendSubscribeMetricId(s, nextRequestId(), true, ids(SUBSCRIBE_METRIC_ID_MAX))
    WsSendBoostMetric(s, nextRequestId(), 2, ids(BOOST_METRIC_ID_MAX))
    const sub = frameView(s.frames[0])
    expect(sub.length).toBe(x2.UGSubscribeMetricIdMsg.size() + SUBSCRIBE_METRIC_ID_MAX * x2.MetricId.size())
    const boost = frameView(s.frames[1])
    expect(boost.length).toBe(x2.UGBoostMetricMsg.size() + BOOST_METRIC_ID_MAX * x2.MetricId.size())
    const last = x2.UGBoostMetricMsg_Decode(boost.view, 0).metric_id
    const lastView = new DataView(last.buffer, last.byteOffset, last.byteLength)
    expect(x2.MetricId_Decode(lastView, (BOOST_METRIC_ID_MAX - 1) * x2.MetricId.size()).index).toBe(BOOST_METRIC_ID_MAX - 1)
  })
})

describe('RequestIdGen', () => {
  it('a generator of its own counts from 1, stamped with the x2write origin', () => {
    const gen = new RequestIdGen()
    const a = gen.next()
    const b = gen.next()
    expect([a.value, b.value]).toEqual([1n, 2n])
    expect(a.proc_id.proctype.value).toBe(ams.ProctypeEnum.x2write)
  })

  // The generated constructor keeps the ProcId by reference, so a shared one
  // would let a caller rewrite the origin of every id minted after it.
  it('gives each minted id its own origin', () => {
    const gen = new RequestIdGen()
    const a = gen.next()
    a.proc_id.value = 0
    expect(gen.next().proc_id.proctype.value).toBe(ams.ProctypeEnum.x2write)
  })

  // Every encoder caller in one process draws from the one shared counter, so
  // two of them never stamp the same request id.
  it('nextRequestId draws from the shared requestIdGen', () => {
    const a = nextRequestId()
    const b = requestIdGen.next()
    const c = nextRequestId()
    expect([b.value - a.value, c.value - b.value]).toEqual([1n, 1n])
  })
})

describe('FETCH_INF', () => {
  it('is the platform inf sequence, 1<<62', () => {
    expect(FETCH_INF).toBe(1n << 62n)
  })
})
