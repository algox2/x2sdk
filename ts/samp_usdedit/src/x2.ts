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
// Target: samp_usdedit (custom) -- The samp_usdedit sample: carts and visitors edit one USD warehouse through X2
// Source: ts/samp_usdedit/src/x2.ts
//

// The viewer's connection to an X2 gateway: one WebSocket that follows streams
// and writes one.  A follow opens the stream for reading and fetches from a
// position to the end of time, so its handler sees every record from there on.
// A range reads a bounded stretch before a stream's eof, a span the stretch
// between two positions, and each ends.
import * as x2 from '@gen/x2_gen'
import {
  FETCH_INF,
  RecordMessages,
  ReadStreamRecord,
  WsSendAuthToken,
  WsSendConnect,
  WsSendFetch,
  WsSendHb,
  WsSendOpenStream,
  WsSendPub,
  nextRequestId,
  processFrames,
  type FrameState,
} from '@lib'
const _text_encoder = new TextEncoder()
const _text_decoder = new TextDecoder()

// One message of a followed stream: its position on the stream, the time in ms
// since the epoch at which X2 sequenced it, and either the key and value of a
// keyed record or raw text.  LIVE is set from the message that reaches the eof
// the stream had at the open.  SNAP names the x2.SnapBegMsg or x2.SnapEndMsg that
// opens or closes a snapshot on a state stream, and OUT_SEQ is the output
// position a SnapBegMsg carries.
export interface Msg {
  seq: bigint
  time: number
  key: string | null
  value: string | null
  del: boolean
  live: boolean
  snap: 'beg' | 'end' | null
  out_seq: bigint
}

type Handler = (msg: Msg) => void

const IN_MAX = 4 << 20

export class Conn {
  ws: WebSocket
  state: FrameState
  // the readers of each stream, by stream id.  The gateway sends the records of
  // every fetch of a stream under the stream's id, so each reader takes the
  // messages of its own read (reader()).
  readers_by_id = new Map<bigint, Set<Handler>>()
  // the answer to each open in flight, by request id, and what a refused open runs
  pending = new Map<bigint, (msg: x2.GUOpenStreamResponseMsg) => void>()
  refused = new Map<bigint, () => void>()
  // the stream that write() opened, with its lane, and the request id of the open
  out: x2.StreamId | null = null
  out_rid: x2.RequestId | null = null
  // the principal the gateway signed the connection in as, '' while anonymous
  username = ''
  // the cluster the gateway named in its connect answer, '' until it arrives
  cluster = ''
  // whether the gateway refused the token the connection signed in with
  authRefused = false
  // ONERROR hears a refusal the gateway sends; ONCLOSE hears the end of the connection, once
  onerror: (text: string) => void = () => {}
  onclose: (text: string) => void = () => {}
  onopen: () => void = () => {}

  // The connection asks for heartbeats and sends one every second, since the
  // gateway drops a connection that stays silent for ten seconds.  Once the
  // connect answer names the cluster, CRED gives that cluster's token: with one
  // the connection signs in and ONOPEN runs when the gateway names the principal,
  // and without one ONOPEN runs at once, anonymous.
  constructor(url: string, private cred: (cluster: string) => string = () => '') {
    this.ws = new WebSocket(url)
    this.ws.binaryType = 'arraybuffer'
    this.state = { in_buf: new Uint8Array(IN_MAX), in_max: IN_MAX, in_start: 0, in_end: 0 }
    let hb: ReturnType<typeof setInterval> | undefined
    let ended = false
    const end = (text: string) => {
      clearInterval(hb)
      if (!ended) {
        ended = true
        this.onclose(text)
      }
    }
    this.ws.onopen = () => {
      WsSendConnect(this.ws, 1, 0)
      hb = setInterval(() => WsSendHb(this.ws), 1000)
    }
    this.ws.onmessage = (ev) => this.receive(new Uint8Array(ev.data as ArrayBuffer))
    this.ws.onerror = () => end('websocket error')
    this.ws.onclose = () => end('connection closed')
  }

  // Follow PATH from position BEG, handing each message to HANDLER in the order
  // of the stream.  ONLIVE runs once the follow has handed over everything the
  // stream held at the open, and ONREFUSED runs when the gateway refuses the open.
  follow(path: string, beg: bigint, handler: Handler, onlive: () => void = () => {}, onrefused: () => void = () => {}) {
    const rid = nextRequestId()
    this.refused.set(rid.value, onrefused)
    this.pending.set(rid.value, (msg) => {
      this.refused.delete(rid.value)
      const eof = msg.end_seq
      let live = beg >= eof
      this.reader(msg.stream_id.value, beg, -1n, (m) => {
        m.live = live || m.seq + 1n >= eof
        handler(m)
        if (m.live && !live) {
          live = true
          onlive()
        }
      })
      WsSendFetch(this.ws, msg.stream_id, beg, FETCH_INF)
      if (live) onlive()
    })
    WsSendOpenStream(this.ws, path, rid, new x2.Openmode(x2.OpenmodeEnum.read))
  }

  // Read the COUNT messages of PATH that start BACK messages before its eof, or
  // those of them the stream holds, and hand them to DONE as span() does.
  range(path: string, back: bigint, count: bigint, done: (msgs: Msg[], eof: bigint) => void) {
    this.span(path, (eof) => {
      const beg = eof > back ? eof - back : 0n
      return [beg, beg + count < eof ? beg + count : eof]
    }, done)
  }

  // Read the messages of PATH from BEG up to END, which BOUNDS works out from the
  // eof the stream has at the open, and hand them to DONE in the order of the
  // stream once the last arrives, with that eof.  DONE gets no message and an eof
  // of -1 when the gateway refuses the open.
  span(path: string, bounds: (eof: bigint) => [bigint, bigint], done: (msgs: Msg[], eof: bigint) => void) {
    const rid = nextRequestId()
    this.refused.set(rid.value, () => done([], -1n))
    this.pending.set(rid.value, (msg) => {
      this.refused.delete(rid.value)
      const eof = msg.end_seq
      const [beg, end] = bounds(eof)
      const got: Msg[] = []
      if (beg >= end) {
        done(got, eof)
        return
      }
      const stop = this.reader(msg.stream_id.value, beg, end, (m) => {
        got.push(m)
        if (m.seq + 1n === end) {
          stop()
          done(got, eof)
        }
      })
      WsSendFetch(this.ws, msg.stream_id, beg, end)
    })
    WsSendOpenStream(this.ws, path, rid, new x2.Openmode(x2.OpenmodeEnum.read))
  }

  // Add a reader of stream ID that hands HANDLER the messages from BEG up to END,
  // or on without end when END is -1, each once and in the order of the stream,
  // and return the call that removes it.  The reader takes a message at or after
  // the position after the last one it took, so the records that another fetch
  // of the same stream sends it, older or repeated ones, pass it by.
  private reader(id: bigint, beg: bigint, end: bigint, handler: Handler): () => void {
    let next = beg
    const one: Handler = (m) => {
      if (m.seq >= next && (end < 0n || m.seq < end)) {
        next = m.seq + 1n
        handler(m)
      }
    }
    const set = this.readers_by_id.get(id) ?? new Set<Handler>()
    set.add(one)
    this.readers_by_id.set(id, set)
    return () => {
      set.delete(one)
      if (set.size === 0) this.readers_by_id.delete(id)
    }
  }

  // Open PATH for writing in a lane of its own, so many pages write one stream,
  // and run ONOPEN once the gateway answers, or ONREFUSED when it refuses the open.
  // publish() sends nothing before the answer.
  write(path: string, onopen: () => void = () => {}, onrefused: () => void = () => {}) {
    const rid = nextRequestId()
    this.refused.set(rid.value, onrefused)
    this.pending.set(rid.value, (msg) => {
      this.refused.delete(rid.value)
      this.out = msg.stream_id
      this.out_rid = rid
      onopen()
    })
    WsSendOpenStream(this.ws, path, rid, new x2.Openmode(x2.OpenmodeEnum.lane))
  }

  // Publish TEXT as one raw record to the stream write() opened, and return
  // whether it went out: false before the open is answered.
  publish(text: string): boolean {
    if (!this.out || !this.out_rid) return false
    const bytes = _text_encoder.encode(text)
    const buf = new Uint8Array(16 + bytes.length)
    const n = x2.RawMsg_Encode(new DataView(buf.buffer), 0, new x2.RawMsg(bytes))
    WsSendPub(this.ws, this.out_rid, this.out, buf.subarray(0, n))
    return true
  }

  // Append DATA to the input and handle every whole frame it completes.
  private receive(data: Uint8Array) {
    const st = this.state
    if (st.in_end + data.length > st.in_max) {
      st.in_buf.set(st.in_buf.subarray(st.in_start, st.in_end), 0)
      st.in_end -= st.in_start
      st.in_start = 0
    }
    st.in_buf.set(data, st.in_end)
    st.in_end += data.length
    processFrames(st, (view, start, type, length) => this.frame(view, start, type, start + length))
  }

  // Handle one frame of TYPE at START, ending at END.
  private frame(view: DataView, start: number, type: number, end: number) {
    if (type === x2.x2_Msgtype.GUConnectMsg) {
      // the token goes only to the cluster it was minted for, as lib_x2cli's In_GUConnectMsg sends it
      this.cluster = x2.GUConnectMsg_Decode(view, start).clustername
      const token = this.cluster ? this.cred(this.cluster) : ''
      if (token) {
        WsSendAuthToken(this.ws, token)
      } else {
        this.onopen()
      }
    } else if (type === x2.x2_Msgtype.GUAuthMsg) {
      // a refused sign-in ends the connection, which the gateway closes
      const msg = x2.GUAuthMsg_Decode(view, start)
      if (msg.status.value === x2.AuthStatusEnum.success) {
        this.username = msg.username
        this.onopen()
      } else {
        this.authRefused = true
        this.onerror(`sign-in refused: ${x2.AuthStatusEnum[msg.status.value] ?? msg.status.value}`)
      }
    } else if (type === x2.x2_Msgtype.GUOpenStreamResponseMsg) {
      const msg = x2.GUOpenStreamResponseMsg_Decode(view, start)
      const ok = this.pending.get(msg.request_id.value)
      this.pending.delete(msg.request_id.value)
      ok?.(msg)
    } else if (type === x2.x2_Msgtype.GUErrorMsg) {
      const msg = x2.GUErrorMsg_Decode(view, start)
      this.pending.delete(msg.request_id.value)
      const refused = this.refused.get(msg.request_id.value)
      this.refused.delete(msg.request_id.value)
      this.onerror(`${x2.ReasonEnum[msg.reason.value] ?? msg.reason.value} ${msg.text}`)
      refused?.()
    } else {
      const rec = ReadStreamRecord(view, start, type)
      const readers = rec ? this.readers_by_id.get(rec.stream) : undefined
      if (rec && readers) {
        for (const one of RecordMessages(view, rec, end)) {
          const msg = decodeMsg(view, one.rec.payload_start, one.rec.stream_seq, one.rec.seq_time_ns)
          for (const handler of [...readers]) handler(msg)
        }
      }
    }
  }
}

// The message at START: a keyed record's key and the text of the raw message it
// wraps, a raw message's text, or the bounds of a snapshot.  Any other message,
// such as a stream's control records, comes back with none of them.
function decodeMsg(view: DataView, start: number, seq: bigint, time_ns: bigint): Msg {
  const type = view.getUint32(start, true)
  const ret: Msg = {
    seq,
    time: Number(time_ns / 1000000n),
    key: null,
    value: null,
    del: false,
    live: false,
    snap: null,
    out_seq: 0n,
  }
  if (type === x2.x2_Msgtype.KeyedMsg) {
    const m = x2.KeyedMsg_Decode(view, start)
    ret.key = m.key
    ret.del = m.flags.del
    if (!ret.del && m.payload.length >= 8) {
      const inner = new DataView(m.payload.buffer, m.payload.byteOffset, m.payload.length)
      ret.value = _text_decoder.decode(x2.RawMsg_Decode(inner, 0).data)
    }
  } else if (type === x2.x2_Msgtype.RawMsg) {
    ret.value = _text_decoder.decode(x2.RawMsg_Decode(view, start).data)
  } else if (type === x2.x2_Msgtype.SnapBegMsg) {
    ret.snap = 'beg'
    ret.out_seq = x2.SnapBegMsg_Decode(view, start).out_seq
  } else if (type === x2.x2_Msgtype.SnapEndMsg) {
    ret.snap = 'end'
  }
  return ret
}
