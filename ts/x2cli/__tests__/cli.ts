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
// Source: ts/x2cli/__tests__/cli.ts
//

// The harness of the unit tests of the x2cli library: one library called as
// the Client calls it, and helpers that make and read its frames.
import * as x2 from '../../gen/x2_gen'
import * as ams from '../../gen/ams_gen'
import * as algo from '../../gen/algo_gen'
import * as lib_x2prot from '../../gen/lib_x2prot_gen'
import { X2cli, type Output } from '../../lib_x2cli/x2cli'

// The x2cli library's own proc id, which every request id the test makes
// carries.
export const CLI_PROC = 7

// A second, in ns.
export const SEC = 1000000000n

// Encode MSG with ENC into a frame.
export function Enc<T>(enc: (view: DataView, offset: number, msg: T) => number, msg: T, cap = 4096): Uint8Array {
  const buf = new Uint8Array(cap)
  const n = enc(new DataView(buf.buffer), 0, msg)
  return buf.slice(0, n)
}

// A view of FRAME, for a generated decoder.
export function View(frame: Uint8Array): DataView {
  return new DataView(frame.buffer, frame.byteOffset, frame.byteLength)
}

// The message type of FRAME.
export function TypeOf(frame: Uint8Array): number {
  return View(frame).getUint32(0, true)
}

// Stream /s, partition 0 and stream 1, and with LANE its write handle.
export function Sid(lane?: number): x2.StreamId {
  const s = new x2.StreamId()
  s.part = 0
  s.stream = 1
  if (lane !== undefined) {
    s.lane = lane
  }
  return s
}

// The request id of the app's request VALUE.
export function AppRid(value: bigint): x2.RequestId {
  return new x2.RequestId(new ams.ProcId(CLI_PROC), value)
}

// One x2cli library, called as the Client calls it, and what its last call
// made: the frames for the gateway, the events for the app and the orders for
// the loop, in order.
export class Cli {
  cli: X2cli
  out: Output[] = []

  constructor() {
    this.cli = new X2cli({
      proc_id: CLI_PROC,
      ngw: 1,
      hb: false,
      hbtimeout: 0,
      pubcredit: false,
      conn_max_retry: 6,
      conn_backoff: 0n,
      conn_timeout: 10n * SEC,
      fsid: new Uint8Array(16),
      token: '',
    })
  }

  // Call the library with CALL, keep what the call made, and return what CALL
  // returned.
  call<T>(call: (cli: X2cli) => T): T {
    const ret = call(this.cli)
    this.out = this.cli.take()
    return ret
  }

  // The message type of each frame and event the last call made, and the
  // kind of each order.
  types(): (number | string)[] {
    return this.out.map((o) => (o.kind === 'gw' || o.kind === 'event' ? TypeOf(o.frame) : o.kind))
  }

  // The frames and events the last call made.
  frames(): Uint8Array[] {
    return this.out.flatMap((o) => (o.kind === 'gw' || o.kind === 'event' ? [o.frame] : []))
  }

  // The opens the last call sent the gateway.
  opens(): x2.UGOpenStreamMsg[] {
    return this.frames()
      .filter((f) => TypeOf(f) === x2.x2_Msgtype.UGOpenStreamMsg)
      .map((f) => x2.UGOpenStreamMsg_Decode(View(f), 0))
  }

  // Hand the library the gateway's message MSG, encoded with ENC.
  gw<T>(enc: (view: DataView, offset: number, msg: T) => number, msg: T) {
    const frame = Enc(enc, msg)
    this.call((c) => c.frame(frame))
  }

  // Dial, connect and log in, and return the opens the login sent.
  login(): x2.UGOpenStreamMsg[] {
    this.call((c) => c.dialed(true))
    const signature = new algo.Signature(lib_x2prot.Client_Signature)
    this.gw(x2.GUConnectMsg_Encode, new x2.GUConnectMsg(0, 10, signature, new x2.Protover(x2.Nsversion_major, x2.Nsversion_minor), new algo.Uuid()))
    this.gw(x2.GUAuthMsg_Encode, new x2.GUAuthMsg(new x2.AuthStatus(x2.AuthStatusEnum.success), '', '', 'anon'))
    return this.opens()
  }

  // Open /s in MODE under the app's id ID.
  open(id: x2.RequestId, mode: number) {
    return this.call((c) => c.open(id, mode, '', '/s'))
  }

  // Answer the open or reopen ID with stream /s at EOF: its write handle,
  // lane 3, for a write open (WRITE), and the stream's id otherwise.
  answer(id: x2.RequestId, write: boolean, eof = 0n) {
    const sid = write ? Sid(3) : Sid()
    this.gw(x2.GUOpenStreamResponseMsg_Encode, new x2.GUOpenStreamResponseMsg(id, sid, eof, 0n, 0n, true, new ams.ProcId(), new ams.ProcId(), '/s'))
  }

  // End the request ID, as the gateway ends an open.
  end(id: x2.RequestId) {
    this.gw(x2.GUEndRequestMsg_Encode, new x2.GUEndRequestMsg(id))
  }

  // Release the app's open ID.
  release(id: x2.RequestId) {
    this.call((c) => c.closeOpen(id))
  }
}

