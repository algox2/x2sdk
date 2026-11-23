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
// Target: tssamp_rpc (custom) -- The samp_rpc page: a client that calls the account service, and every account it answers for
// Source: ts/samp_rpc/src/service.ts
//

// The account service as the page knows it, and the page as one of its clients.
//
// A client calls the service by writing an ams.SampRpcReqMsg to
// /public/rpc/req: an account, an amount, the client's name and a nonce.  A
// positive amount deposits, a negative one withdraws, and 0 asks the balance.
// samp_rpc reads the calls in the order the stream holds them, and writes one
// ams.SampRpcReplyMsg per call to /public/rpc/reply.  The reply carries the
// balance after the call, and ok:N when a withdrawal would have left the
// balance below 0.  It names the client and the nonce of its call.
//
// The page reads every reply from the first and follows the tail.  So it knows
// every account's newest balance, whichever client moved it, and it picks its
// own replies out by its name and the nonce.  A call that waits more than
// TIMEOUT_MS for its reply says that the service is not running.
//
// The page runs on the JavaScript event loop.  Its fields change only in its
// listener on the Client and in its calls, and each listener notifies the page
// through onChange.
import * as x2 from '../../gen/x2_gen'
import * as ams from '../../gen/ams_gen'
import { Client, MessagesOf, TAIL, type ClientEvent, type Refusal } from '../../lib_x2cli/client'
import { readStream, type StreamRead } from '../../lib_x2cli/reader'
import { openWriter, ReopenedError, type Writer } from '../../lib_x2cli/writer'

export const REQ_PATH = '/public/rpc/req'
export const REPLY_PATH = '/public/rpc/reply'
// how many replies the page keeps, newest first
const NREPLY = 100
// how long the page waits after a refused open before it asks again
const RETRY_MS = 3000
// how long a call waits for its reply before the page says the service is down
const TIMEOUT_MS = 5000

// One reply: the call's ACCT, AMOUNT, CLIENT and NONCE, whether it moved the
// amount (OK), and the BALANCE after it.  MINE says the page made the call, and
// AT is when the page read it, in ms of the page's clock.
export interface Reply {
  acct: number
  amount: number
  ok: boolean
  balance: number
  client: string
  nonce: bigint
  mine: boolean
  at: number
}

// One call of this page that waits for its reply: its ACCT, AMOUNT and NONCE,
// and when it went out, in ms of the page's clock.
export interface Call {
  acct: number
  amount: number
  nonce: bigint
  sent: number
}

export type ServiceStatus = 'connecting' | 'waiting' | 'live' | 'offline' | 'failed'

// The URL of the gateway that serves this page: the page's own origin, at
// /.well-known/x2, which the dev server or x2ui's nginx relays.
export function SameOriginGw(): string {
  return `${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}/.well-known/x2`
}

// The record frame of the call of CLIENT with NONCE that moves AMOUNT into ACCT.
function CallRecord(acct: number, amount: number, client: string, nonce: bigint): Uint8Array {
  const buf = new Uint8Array(64 + 3 * client.length)
  const msg = new ams.SampRpcReqMsg(nonce, acct, BigInt(amount), client)
  return buf.subarray(0, ams.SampRpcReqMsg_Encode(new DataView(buf.buffer), 0, msg))
}

export class Service {
  readonly client: Client
  // the name this page calls under, which its replies name back
  readonly name = `web-${Math.random().toString(36).slice(2, 7)}`
  replies: Reply[] = [] // newest first
  nreply = 0
  balance = new Map<number, Reply>() // each account's newest reply
  waiting = new Map<bigint, Call>() // this page's calls with no reply yet, by nonce
  status: ServiceStatus = 'connecting'
  why = ''
  #writer: Writer | null = null
  #reply: StreamRead | null = null
  #joining = false
  #nonce = BigInt(Date.now()) * 1000n
  #listeners: Array<() => void> = []

  // The page's view of the service, on a Client that dials the gateway GW.
  constructor(gw: string = SameOriginGw()) {
    this.client = new Client({ gw, hb: true })
    this.client.on((ev) => this.#event(ev))
  }

  // Call FN after every change of the fields.  Returns the call that stops it.
  onChange(fn: () => void): () => void {
    this.#listeners = [...this.#listeners, fn]
    return () => {
      this.#listeners = this.#listeners.filter((l) => l !== fn)
    }
  }

  // Dial the gateway.  The first login opens the requests for writing and
  // reads the replies.
  start() {
    this.client.start()
  }

  // Call the service to move AMOUNT into ACCT: a deposit when positive, a
  // withdrawal when negative, and a question of the balance when 0.  The
  // reply arrives on the reply stream, and the page takes it from there.
  call(acct: number, amount: number) {
    if (this.#writer) {
      const nonce = this.#nonce++
      this.waiting.set(nonce, { acct, amount, nonce, sent: Date.now() })
      this.#publish([CallRecord(acct, amount, this.name, nonce)])
      this.#notify()
    }
  }

  // Whether a call of this page has waited more than TIMEOUT_MS before NOW.
  stalledQ(now: number = Date.now()): boolean {
    return [...this.waiting.values()].some((c) => now - c.sent > TIMEOUT_MS)
  }

  // Publish RECORDS on the requests.  After a lost connection the writer
  // reopens the stream and refuses the next publish with ReopenedError, so
  // publish the records again at the reopen's eof.
  #publish(records: Uint8Array[]) {
    this.#writer
      ?.publish(records)
      .catch((e) => (e instanceof ReopenedError ? this.#publish(records) : this.#fail(String(e))))
  }

  // Take one event of the Client.
  #event(ev: ClientEvent) {
    if (ev.kind === 'authok' && !this.#joining && !this.#writer) {
      this.#joining = true
      this.#tryJoin()
    } else if (ev.kind === 'authok' && this.status === 'offline') {
      this.status = 'live'
      this.#notify()
    } else if (ev.kind === 'records' && this.#replySid(ev.rid) !== null) {
      for (const m of MessagesOf(ev, this.#replySid(ev.rid))) {
        this.#take(m.payload)
      }
      this.#notify()
    } else if (ev.kind === 'disconnected' && this.status === 'live') {
      this.status = 'offline'
      this.#notify()
    } else if (ev.kind === 'ended') {
      this.#fail(`the client ended, reason ${ev.reason}`)
    }
  }

  // The stream id of the reply stream when RID is its fetch, or null.
  #replySid(rid: bigint): bigint | null {
    let ret: bigint | null = null
    for (const [sid, fetch] of this.#reply?.fetches ?? []) {
      if (fetch === rid) {
        ret = sid
      }
    }
    return ret
  }

  // Join, and when the gateway refuses an open, as it does for a stream that
  // does not exist yet, wait RETRY_MS and ask again.  The Demo script's first
  // step makes the streams, and grants the page the write it needs.
  #tryJoin() {
    this.#join().catch((e) => {
      if (this.status !== 'failed') {
        this.status = 'waiting'
        this.why = String(e instanceof Error ? e.message : e)
        this.#notify()
        setTimeout(() => this.#tryJoin(), RETRY_MS)
      }
    })
  }

  // Open the requests for writing, and read the replies from the first,
  // following the tail.
  async #join() {
    this.#writer = await openWriter(this.client, REQ_PATH, 'lane')
    this.#reply = readStream(
      this.client,
      REPLY_PATH,
      (o) => [o.beg, TAIL],
      new x2.FetchFlags(),
      (ref: Refusal) => this.#fail(`the client refused the read, why ${ref.why}`),
    )
    this.status = 'live'
    this.#notify()
  }

  // Take one record of the replies, PAYLOAD.  A record that is no reply, such
  // as a time marker, is passed over.
  #take(payload: Uint8Array) {
    const view = new DataView(payload.buffer, payload.byteOffset, payload.byteLength)
    if (payload.length >= 8 && view.getUint32(0, true) === ams.ams_Msgtype.SampRpcReplyMsg) {
      const msg = ams.SampRpcReplyMsg_Decode(view, 0)
      const mine = msg.client === this.name && this.waiting.has(msg.nonce)
      const reply: Reply = {
        acct: msg.acct,
        amount: Number(msg.amount),
        ok: msg.ok,
        balance: Number(msg.balance),
        client: msg.client,
        nonce: msg.nonce,
        mine,
        at: Date.now(),
      }
      if (mine) {
        this.waiting.delete(msg.nonce)
      }
      this.replies.unshift(reply)
      this.nreply++
      if (this.replies.length > NREPLY) {
        this.replies.pop()
      }
      this.balance.set(reply.acct, reply)
    }
  }

  // Fail the page for WHY; the first failure stands.
  #fail(why: string) {
    if (this.status !== 'failed') {
      this.status = 'failed'
      this.why = why
      this.#notify()
    }
  }

  #notify() {
    for (const fn of this.#listeners) {
      fn()
    }
  }
}
