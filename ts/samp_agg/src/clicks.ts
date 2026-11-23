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
// Target: tssamp_agg (custom) -- The samp_agg page: click buttons, and the counts samp_agg makes of each window
// Source: ts/samp_agg/src/clicks.ts
//

// The click counter as the page knows it: the clicks it reads and writes, and
// the counts that samp_agg writes back.
//
// A click is an ams.SampAggClickMsg on /public/clicks: the page it was on and
// the time it happened, its event time.  samp_agg reads the clicks and counts
// them per page in windows of event time, 15 seconds by default.  When a
// window closes it writes one ams.SampAggWindowMsg per page to
// /public/clickstat.  A click stamped inside a window that has closed already
// is late, and samp_agg writes an ams.SampAggLateMsg for it instead.
//
// A window closes on event time, not on the clock on the wall.  The counter's
// clock is the latest event time among the clicks it read, so a window closes
// when a click arrives stamped past its end, plus the out-of-order bound.  A
// window that no later click passes stays open however long ago it ended.
//
// The page reads both streams from their first record and follows them.  From
// the clicks it keeps its own tally of the window the latest click falls in,
// which samp_agg has not counted yet.  From the output it keeps the counts
// samp_agg wrote, which are the result.
//
// The counter runs on the JavaScript event loop beside the page.  Its fields
// change only in its listener on the Client and in its calls, and each
// listener notifies the page through onChange.
import * as x2 from '../../gen/x2_gen'
import * as ams from '../../gen/ams_gen'
import { UnTime } from '../../gen/algo_gen'
import { Client, MessagesOf, TAIL, type ClientEvent, type Refusal } from '../../lib_x2cli/client'
import { readStream, type StreamRead } from '../../lib_x2cli/reader'
import { openWriter, ReopenedError, type Writer } from '../../lib_x2cli/writer'

export const CLICK_PATH = '/public/clicks'
export const STAT_PATH = '/public/clickstat'
// the pages the page offers a button for, the ones the Demo script clicks
export const PAGES = ['/home', '/docs', '/pricing', '/help']
// samp_agg's default window, until a window it wrote says otherwise
const SIZE_MS = 15000
// how many clicks back the page keeps, enough for the windows it shows
const NCLICK = 5000
// how many late clicks the page keeps, newest first
const NLATE = 20
// how long the page waits after a refused open before it asks again
const RETRY_MS = 3000
// how long after a click past a window's end samp_agg is given to write the
// window, before the page says the counter is not running
const STALL_MS = 5000

const NS_PER_MS = 1000000n

// One click: the PAGE it was on, its event TIME in ms since the epoch, and
// READ_AT, the page's clock when the page read it.
export interface Click {
  page: string
  time: number
  read_at: number
}

// One count samp_agg wrote: the clicks on PAGE in the window from START to END,
// in ms since the epoch.  NEMIT counts the times samp_agg wrote the window,
// which is above 1 when the window counted a late click.
export interface Window {
  page: string
  start: number
  end: number
  count: number
  nemit: number
}

export type CounterStatus = 'connecting' | 'waiting' | 'live' | 'offline' | 'failed'

// The URL of the gateway that serves this page: the page's own origin, at
// /.well-known/x2, which the dev server or x2ui's nginx relays.
export function SameOriginGw(): string {
  return `${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}/.well-known/x2`
}

// The record frame of a click on PAGE at TIME_MS.
function ClickRecord(page: string, time_ms: number): Uint8Array {
  const buf = new Uint8Array(64 + 3 * page.length)
  const n = ams.SampAggClickMsg_Encode(new DataView(buf.buffer), 0, new ams.SampAggClickMsg(new UnTime(BigInt(time_ms) * NS_PER_MS), page))
  return buf.subarray(0, n)
}

// The ms since the epoch of UNTIME.
function MsOf(untime: UnTime): number {
  return Number(untime.value / NS_PER_MS)
}

export class Counter {
  readonly client: Client
  clicks: Click[] = [] // the clicks read, oldest first, at most NCLICK
  nclick = 0 // clicks read since the page opened
  windows = new Map<string, Window>() // by start and page
  late: Click[] = [] // late clicks, newest first
  nlate = 0
  size_ms = SIZE_MS
  status: CounterStatus = 'connecting'
  why = ''
  #writer: Writer | null = null
  #click: StreamRead | null = null
  #stat: StreamRead | null = null
  #joining = false
  #listeners: Array<() => void> = []

  // The counter, on a Client that dials the gateway GW.
  constructor(gw: string = SameOriginGw()) {
    this.client = new Client({ gw, hb: true })
    this.client.on((ev) => this.#event(ev))
  }

  // Call FN after every change of the counter's fields.  Returns the call that stops it.
  onChange(fn: () => void): () => void {
    this.#listeners = [...this.#listeners, fn]
    return () => {
      this.#listeners = this.#listeners.filter((l) => l !== fn)
    }
  }

  // Dial the gateway.  The first login joins: it opens the clicks for writing
  // and reads both streams.
  start() {
    this.client.start()
  }

  // The latest event time among the clicks read, in ms, or 0 before the first.
  clock(): number {
    return this.clicks.length > 0 ? Math.max(...this.clicks.slice(-200).map((c) => c.time)) : 0
  }

  // The start of the window the latest click falls in, in ms.
  openStart(): number {
    const clock = this.clock()
    return clock - (clock % this.size_ms)
  }

  // The clicks on each of PAGES in the window the latest click falls in, which
  // samp_agg counts when a later click closes the window.
  openCount(): Map<string, number> {
    const start = this.openStart()
    const ret = new Map<string, number>(PAGES.map((p) => [p, 0]))
    for (const c of this.clicks) {
      if (c.time >= start && c.time < start + this.size_ms) {
        ret.set(c.page, (ret.get(c.page) ?? 0) + 1)
      }
    }
    return ret
  }

  // The windows samp_agg wrote, newest first, as one entry per start with
  // the count of each page.
  closed(): Array<{ start: number; end: number; count: Map<string, Window> }> {
    const by = new Map<number, { start: number; end: number; count: Map<string, Window> }>()
    for (const w of this.windows.values()) {
      const e = by.get(w.start) ?? { start: w.start, end: w.end, count: new Map() }
      e.count.set(w.page, w)
      by.set(w.start, e)
    }
    return [...by.values()].sort((a, b) => b.start - a.start)
  }

  // Whether samp_agg seems stopped: a click passed the end of a window holding
  // clicks STALL_MS or more before NOW, and samp_agg wrote no count for it.
  stalledQ(now: number = Date.now()): boolean {
    const clock = this.clock()
    const prev = this.openStart() - this.size_ms
    const held = this.clicks.some((c) => c.time >= prev && c.time < prev + this.size_ms)
    const counted = [...this.windows.values()].some((w) => w.start === prev)
    const passed = this.clicks.find((c) => c.time >= prev + this.size_ms)
    return held && !counted && passed !== undefined && clock > 0 && now - passed.read_at > STALL_MS
  }

  // Click PAGE now.  The click counts once it comes back on the stream.  The
  // Demo script stamps clicks up to a minute and a half ahead of the wall
  // clock, and samp_agg's clock then runs ahead too.  A click stamped by the
  // wall clock would count as late until the wall clock caught up, so the page
  // stamps it no earlier than the latest click, in the window it shows open.
  click(page: string) {
    this.#publish([ClickRecord(page, Math.max(Date.now(), this.clock()))])
  }

  // Click PAGE at a time inside the window before the open one, as a click
  // that reaches the site late would be stamped.  samp_agg writes it as late
  // once a click has closed that window, and counts it in the window otherwise.
  clickLate(page: string) {
    const time = this.openStart() - this.size_ms / 2
    this.#publish([ClickRecord(page, time > 0 ? time : Date.now() - this.size_ms)])
  }

  // Publish RECORDS on the clicks.  After a lost connection the writer reopens
  // the stream and refuses the next publish with ReopenedError, so publish
  // the records again at the reopen's eof.  Any other refusal fails the page.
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
    } else if (ev.kind === 'records' && this.#fetchOf(this.#click, ev.rid) !== null) {
      for (const m of MessagesOf(ev, this.#fetchOf(this.#click, ev.rid))) {
        this.#takeClick(m.payload)
      }
      this.#notify()
    } else if (ev.kind === 'records' && this.#fetchOf(this.#stat, ev.rid) !== null) {
      for (const m of MessagesOf(ev, this.#fetchOf(this.#stat, ev.rid))) {
        this.#takeStat(m.payload)
      }
      this.#notify()
    } else if (ev.kind === 'disconnected' && this.status === 'live') {
      this.status = 'offline'
      this.#notify()
    } else if (ev.kind === 'ended') {
      this.#fail(`the client ended, reason ${ev.reason}`)
    }
  }

  // The stream id that READ fetches under request id RID, or null.
  #fetchOf(read: StreamRead | null, rid: bigint): bigint | null {
    let ret: bigint | null = null
    for (const [sid, fetch] of read?.fetches ?? []) {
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

  // Open the clicks for writing, and read both streams from their first
  // record, following the tail.
  async #join() {
    this.#writer = await openWriter(this.client, CLICK_PATH, 'lane')
    const whole = (o: Extract<ClientEvent, { kind: 'opened' }>): [bigint, bigint] => [o.beg, TAIL]
    const refused = (ref: Refusal) => this.#fail(`the client refused a read, why ${ref.why}`)
    this.#click = readStream(this.client, CLICK_PATH, whole, new x2.FetchFlags(), refused)
    this.#stat = readStream(this.client, STAT_PATH, whole, new x2.FetchFlags(), refused)
    this.status = 'live'
    this.#notify()
  }

  // Take one record of the clicks, PAYLOAD.  A record that is no click, such
  // as a time marker, is passed over.
  #takeClick(payload: Uint8Array) {
    const view = new DataView(payload.buffer, payload.byteOffset, payload.byteLength)
    if (payload.length >= 8 && view.getUint32(0, true) === ams.ams_Msgtype.SampAggClickMsg) {
      const msg = ams.SampAggClickMsg_Decode(view, 0)
      const click: Click = { page: msg.page, time: MsOf(msg.time), read_at: Date.now() }
      this.clicks.push(click)
      this.nclick++
      if (this.clicks.length > NCLICK) {
        this.clicks.shift()
      }
    }
  }

  // Take one record of samp_agg's output, PAYLOAD: a window or a late click.
  #takeStat(payload: Uint8Array) {
    const view = new DataView(payload.buffer, payload.byteOffset, payload.byteLength)
    const type = payload.length >= 8 ? view.getUint32(0, true) : -1
    if (type === ams.ams_Msgtype.SampAggWindowMsg) {
      const msg = ams.SampAggWindowMsg_Decode(view, 0)
      const start = MsOf(msg.start)
      const end = MsOf(msg.end)
      const key = `${start} ${msg.page}`
      const nemit = (this.windows.get(key)?.nemit ?? 0) + 1
      this.windows.set(key, { page: msg.page, start, end, count: Number(msg.count), nemit })
      this.size_ms = end - start
    } else if (type === ams.ams_Msgtype.SampAggLateMsg) {
      const msg = ams.SampAggLateMsg_Decode(view, 0)
      this.late.unshift({ page: msg.page, time: MsOf(msg.time), read_at: Date.now() })
      this.nlate++
      if (this.late.length > NLATE) {
        this.late.pop()
      }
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
