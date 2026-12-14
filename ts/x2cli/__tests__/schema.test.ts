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
// Source: ts/x2cli/__tests__/schema.test.ts
//

// The schema loader of schema.ts, handed constructed client events, with a
// client that records the opens and key queries the loader sends.  The client
// maps type numbers with an x2cli library that registered the order layout at
// 0x80000005, so the records carry the app's number 2004, as the Client hands
// them to an app.  The expected values are those of lib_x2cli's schema.cpp and
// field.cpp; the comptest atf_x2cli.AppmsgField prints the same field rows
// with the C++ x2read.
import { describe, it, expect, vi } from 'vitest'
import * as x2 from '../../gen/x2_gen'
import * as ams from '../../gen/ams_gen'
import { AbsentEnum, FieldkindEnum } from '../../gen/lib_x2cli_gen'
import type { Client, ClientEvent } from '../../lib_x2cli/client'
import { FieldvalText, Schema } from '../../lib_x2cli/schema'
import { LayoutStore } from '../../lib_x2cli/layout'
import { GetSchemaId, SchemaIdText } from '../../lib_x2cli/lib_x2prot'
import { AppRid, Cli, Enc, Sid, TypeOf, View } from './cli'

const ORDER = ams.SampMengNewOrderReqMsg_Openacr
const ORDER_NAME = 'ams.SampMengNewOrderReqMsg'
const ORDER_ID = '88a362a7-18a1-d740-702f-3a23d1de1f8c'
const APPTYPE = 0x80000005
const OPEN = 1n
const SCHEMA_SID = 77n

// A client as the loader calls it: the opens and the key queries it was sent,
// request ids of its own, and the type numbers of an x2cli library that
// registered the order layout and settled it at APPTYPE.
class FakeClient {
  opens: string[] = []
  sent: Uint8Array[] = []
  next = 100n
  cli = new Cli()

  constructor() {
    this.cli.call((x) => x.start())
    this.cli.call((x) => x.appmsgRegister(ORDER))
    this.cli.login()
    const ask = this.cli.frames().filter((f) => TypeOf(f) === x2.x2_Msgtype.UGCmdMsg)
    const id = x2.UGCmdMsg_Decode(View(ask[0]), 0).request_id
    const row = `x2db.appmsg  appmsg:${ORDER_ID}  type:${APPTYPE}`
    this.cli.gw(x2.GUCmdOutputMsg_Encode, new x2.GUCmdOutputMsg(id, new ams.ProcId(), undefined, 'stdout', row))
  }

  open(name: string): bigint {
    this.opens.push(name)
    return OPEN
  }

  requestId(): x2.RequestId {
    return AppRid(this.next++)
  }

  send(frame: Uint8Array): undefined {
    this.sent.push(frame.slice())
    return undefined
  }

  appmsgClusterType(msg: Uint8Array): number {
    return this.cli.cli.appmsgClusterType(msg)
  }

  // The request id and the key of each key query sent since the last call.
  asks(): [bigint, string][] {
    const ret = this.sent.map((f): [bigint, string] => {
      const q = x2.UGQueryKeyMsg_Decode(View(f), 0)
      return [q.request_id.value, x2.Key_Decode(View(q.key), 0).key]
    })
    this.sent = []
    return ret
  }
}

// An order of type TYP whose header says it is LEN bytes long, cut to LEN
// bytes: ioc Y, qty -5, price 1234567890123, symbol AB and user 9.
function Order(len = 33, typ = 2004): Uint8Array {
  const ret = new Uint8Array(33)
  const view = new DataView(ret.buffer)
  view.setUint32(0, typ, true)
  view.setUint32(4, len, true)
  ret[8] = 1
  view.setInt32(9, -5, true)
  view.setBigInt64(13, 1234567890123n, true)
  ret.set(new TextEncoder().encode('AB'), 21)
  view.setUint32(29, 9, true)
  return ret.slice(0, len)
}

// A Txnmsg frame of stream /s that carries MSGS.
function Txn(...msgs: Uint8Array[]): Uint8Array {
  const payload = new Uint8Array(msgs.reduce((n, m) => n + m.length, 0))
  let at = 0
  for (const m of msgs) {
    payload.set(m, at)
    at += m.length
  }
  return Enc(x2.Txnmsg_Encode, new x2.Txnmsg(Sid(), 0n, 0n, 0n, 0, 0, undefined, undefined, msgs.length, payload))
}

// The "records" event of fetch RID that carries the record TXN.
function Records(rid: bigint, txn: Uint8Array): ClientEvent {
  return { kind: 'records', rid, skip: 0, records: [], carriers: [], txn }
}

// The "gwmsg" event that carries the answer to query RID holding the records REC.
function Answer(rid: bigint, ...rec: Uint8Array[]): ClientEvent {
  const buf = new Uint8Array(rec.reduce((n, r) => n + r.length, 0))
  let at = 0
  for (const r of rec) {
    buf.set(r, at)
    at += r.length
  }
  return { kind: 'gwmsg', msg: Enc(x2.GUQueryRecMsg_Encode, new x2.GUQueryRecMsg(AppRid(rid), buf)) }
}

// The "gwmsg" event that ends request RID.
function End(rid: bigint): ClientEvent {
  return { kind: 'gwmsg', msg: Enc(x2.GUEndRequestMsg_Encode, new x2.GUEndRequestMsg(AppRid(rid))) }
}

// A /sys/schema record of the keyed message under KEY that wraps PAYLOAD.
function Keyed(key: string, payload: Uint8Array): Uint8Array {
  return Txn(Enc(x2.KeyedMsg_Encode, new x2.KeyedMsg(undefined, undefined, key, payload)))
}

// The answer to ask RID that holds the x2db.appmsg row ROW under appmsg/APPTYPE,
// or under KEY.
function AppmsgAnswer(rid: bigint, row: string, key = `appmsg/${APPTYPE}`): ClientEvent {
  return Answer(rid, Keyed(key, Enc(x2.SsimMsg_Encode, new x2.SsimMsg(undefined, row))))
}

// The answer to ask RID that holds the openacr layout TEXT under key ID.
function LayoutAnswer(rid: bigint, id: string, text = ORDER): ClientEvent {
  const schema = new x2.SchemaMsg(new x2.Schemakind(x2.SchemakindEnum.openacr), ORDER_NAME, new TextEncoder().encode(text))
  return Answer(rid, Keyed(id, Enc(x2.SchemaMsg_Encode, schema, 8192)))
}

// The x2db.appmsg row that gives the order layout APPTYPE.
const ROW = `x2db.appmsg  appmsg:${ORDER_ID}  type:${APPTYPE}  ctype:${ORDER_NAME}`

// The id of TEXT, a layout of the order message.
function LayoutId(text: string): string {
  return SchemaIdText(GetSchemaId(x2.SchemakindEnum.openacr, ORDER_NAME, text))
}

// A HeadersMsg frame that wraps PAYLOAD under the headers HDRS, each a name
// and a value, laid out byte by byte as the canonical header block.
function Headers(hdrs: [string, string][], payload: Uint8Array): Uint8Array {
  const te = new TextEncoder()
  const parts: number[] = []
  for (const [name, value] of hdrs) {
    const n = te.encode(name)
    const v = te.encode(value)
    parts.push(n.length & 0xff, n.length >> 8, ...n)
    parts.push(v.length & 0xff, (v.length >> 8) & 0xff, (v.length >> 16) & 0xff, v.length >>> 24, ...v)
  }
  const ret = new Uint8Array(12 + parts.length + payload.length)
  const view = new DataView(ret.buffer)
  view.setUint32(0, x2.x2_Msgtype.HeadersMsg, true)
  view.setUint32(4, ret.length, true)
  view.setUint32(8, parts.length, true)
  ret.set(parts, 12)
  ret.set(payload, 12 + parts.length)
  return ret
}

// A client whose type numbers are as many as a writer picks: a record of local
// type T from 5000 on carries the cluster number 0x90000000 + T, so each names
// a schema the loader has not met.
class WideClient extends FakeClient {
  appmsgClusterType(msg: Uint8Array): number {
    const typ = new DataView(msg.buffer, msg.byteOffset).getUint32(0, true)
    return typ >= 5000 ? 0x90000000 + typ : super.appmsgClusterType(msg)
  }
}

// A client as the layout store calls it: the opens, publishes, fetches,
// closes and registrations it was made to send.
class StoreClient {
  opens: string[] = []
  published = 0
  registered: string[] = []
  reads: [bigint, bigint, bigint, number][] = []
  sent: Uint8Array[] = []
  closes = 0
  next = 100n

  open(name: string): bigint {
    this.opens.push(name)
    return OPEN
  }

  requestId(): x2.RequestId {
    return AppRid(this.next++)
  }

  publish(): undefined {
    this.published++
    return undefined
  }

  sync(): undefined {
    return undefined
  }

  read(sid: bigint, beg: bigint, end: bigint, flags: x2.FetchFlags): bigint {
    this.reads.push([sid, beg, end, flags.acklevel])
    return this.next++
  }

  send(frame: Uint8Array): undefined {
    this.sent.push(frame.slice())
    return undefined
  }

  closeOpen(): undefined {
    this.closes++
    return undefined
  }

  appmsgRegister(text: string): undefined {
    this.registered.push(text)
    return undefined
  }
}

// Log loader S in on client C and answer its open of /sys/schema, and check
// that the app hears the login alone.
function Login(s: Schema, c: FakeClient) {
  const auth: ClientEvent = { kind: 'authok', user: 'anon', clustername: '', acklevel: 0, hbtimeout: 0, addr: '' }
  expect(s.handle(c as unknown as Client, auth)).toEqual([auth])
  const opened: ClientEvent = {
    kind: 'opened', rid: OPEN, sid: SCHEMA_SID, eof: 0n, beg: 0n, partBeg: 0n, single: true, reopen: false, write: false, name: '/sys/schema',
  }
  expect(s.handle(c as unknown as Client, opened)).toEqual([])
}

// Hand S event E on client C, and return the events S returns.
function H(s: Schema, c: FakeClient, e: ClientEvent): ClientEvent[] {
  return s.handle(c as unknown as Client, e)
}

// Read field PATH of MSG with S on client C, as FieldvalText prints it.
function F(s: Schema, c: FakeClient, msg: Uint8Array, path: string, want: number = FieldkindEnum.any): string {
  return FieldvalText(s.field(c as unknown as Client, msg, path, want))
}

// The row FieldvalText prints of a field absent as ABSENT.
function AbsentText(absent: string): string {
  return `lib_x2cli.Fieldval  kind:any  absent:${absent}  i:0  d:0  str:""`
}

// The login a layout store hears, at the cluster's acklevel ACKLEVEL.
function StoreAuth(acklevel: number): ClientEvent {
  return { kind: 'authok', user: 'op', clustername: '', acklevel, hbtimeout: 0, addr: '' }
}

// The answer of the store's open of /sys/schema for write, at eof EOF.
function WriteOpened(eof = 0n): ClientEvent {
  return {
    kind: 'opened', rid: OPEN, sid: SCHEMA_SID, eof, beg: 0n, partBeg: 0n, single: true, reopen: eof !== 0n, write: true, name: '/sys/schema',
  }
}

// The answer of the sync of /sys/schema, at eof EOF.
function SyncEnd(eof: bigint): ClientEvent {
  return { kind: 'syncend', sid: SCHEMA_SID, eof, why: x2.UASyncEndMsg_why_Enum.answered, reason: 0, text: '' }
}

describe('lib_x2cli schema', () => {
  // Hand records that name more fresh schemas than max_schema_miss, and check
  // that the loader holds at most that many queries and unknown entries, and
  // delivers the records that waited for room in order:
  // 1. With a cap of 2, hand four records of four fetches, each naming a new
  //    type number, and check that the app hears none and two key queries go out.
  // 2. Settle each query unknown, and check that after each settle at most 2
  //    queries are out, and that the records reach the app in fetch order.
  // 3. Check that two of the four unknown entries were deleted past the cap, and
  //    that two records found no room.
  it('caps the key queries out and the unknown entries held, and parks for room', () => {
    const s = new Schema(2)
    const c = new WideClient()
    Login(s, c)
    const recs = [10n, 11n, 12n, 13n].map((rid, i) => Records(rid, Txn(Order(33, 5000 + i))))
    const heard: bigint[] = []
    const out = new Set<bigint>()
    const hear = (evs: ClientEvent[]) => {
      for (const e of evs) {
        heard.push(e.kind === 'records' ? e.rid : -1n)
      }
    }
    const take = () => {
      for (const [rid] of c.asks()) {
        out.add(rid)
      }
      expect(out.size).toBeLessThanOrEqual(2)
    }
    for (const r of recs) {
      hear(H(s, c, r))
    }
    take()
    expect(heard).toEqual([])
    expect(out.size).toBe(2)
    expect(s.nSchemaAskFull).toBe(2)
    for (let n = 0; n < 8 && heard.length < 4; n++) {
      const rid = [...out][0]
      out.delete(rid)
      hear(H(s, c, End(rid)))
      take()
    }
    expect(heard).toEqual([10n, 11n, 12n, 13n])
    expect(out.size).toBe(0)
    expect(s.nSchemaEvict).toBe(2)
    expect(s.nSchemaAskFull).toBe(2)
  })

  // Hand the loader a record that names more unknown schemas than maxSchemaMiss,
  // and check that it reaches the app, and that a cap of 0 keeps the entry it
  // returns (lib_x2cli.SchemaWalkResume):
  // 1. With a cap of 2, hand one record of 5 messages that each name another
  //    fresh schema, and check that the app hears nothing.
  // 2. End the key query first in line with no record, until none is out, at
  //    most 20 times.
  // 3. Check that 5 queries ended, that the record reached the app, and that 3
  //    unknown entries were deleted past the cap.
  // 4. Set the cap to 0 and hand a record of one new schema, and check that it
  //    reaches the app at once, and that the loader deleted the 2 older unknown
  //    entries and kept the new one.
  it('delivers a record that names more unknown schemas than the cap', () => {
    const s = new Schema(2)
    const c = new WideClient()
    Login(s, c)
    const rec = Records(20n, Txn(...[0, 1, 2, 3, 4].map((i) => Order(33, 5000 + i))))
    let heard = 0
    const out: bigint[] = []
    const hear = (evs: ClientEvent[]) => {
      heard += evs.filter((e) => e.kind === 'records').length
    }
    const take = () => {
      for (const [rid] of c.asks()) {
        out.push(rid)
      }
    }
    hear(H(s, c, rec))
    take()
    expect(heard).toBe(0)
    let nend = 0
    while (nend < 20 && out.length > 0) {
      hear(H(s, c, End(out.shift()!)))
      nend++
      take()
    }
    expect(nend).toBe(5)
    expect(heard).toBe(1)
    expect(s.nSchemaEvict).toBe(3)
    s.maxSchemaMiss = 0
    expect(H(s, c, Records(21n, Txn(Order(33, 5005))))).toHaveLength(1)
    expect(s.nSchemaEvict).toBe(5)
  })

  // Fetch records of an app message whose layout the loader has not met, and
  // check that they wait for the layout and then reach the app in order:
  // 1. Log in, and check that the loader opens /sys/schema once.
  // 2. Hand two records and the end of fetch 5, and check that the app hears
  //    none of them and that one key query asks for appmsg/<type>.
  // 3. Hand a record of fetch 6 that holds no app message, and check that it
  //    reaches the app at once.
  // 4. Answer the query with the x2db.appmsg row, and check that the app
  //    still hears nothing and that a key query asks for the layout's id.
  // 5. Answer that query with the layout, and check that the two records and
  //    the end of fetch 5 reach the app in the order they came.
  it('parks the records of a fetch until the layout settles', () => {
    const s = new Schema()
    const c = new FakeClient()
    Login(s, c)
    expect(c.opens).toEqual(['/sys/schema'])
    const first = Records(5n, Txn(Order()))
    const second = Records(5n, Txn(Order(), Order()))
    const end: ClientEvent = { kind: 'fetchend', rid: 5n, retcode: 0, text: '' }
    expect(H(s, c, first)).toEqual([])
    expect(H(s, c, second)).toEqual([])
    expect(H(s, c, end)).toEqual([])
    const asks = c.asks()
    expect(asks.map((a) => a[1])).toEqual([`appmsg/${APPTYPE}`])
    const raw = Records(6n, Txn(Enc(x2.RawMsg_Encode, new x2.RawMsg(new TextEncoder().encode('text')))))
    expect(H(s, c, raw)).toEqual([raw])
    expect(H(s, c, AppmsgAnswer(asks[0][0], ROW))).toEqual([])
    const layout = c.asks()
    expect(layout.map((a) => a[1])).toEqual([ORDER_ID])
    const got = H(s, c, LayoutAnswer(layout[0][0], ORDER_ID))
    expect(got.map((e) => e.kind)).toEqual(['records', 'records', 'fetchend'])
    expect(got.map((e) => (e.kind === 'records' ? e.txn : null))).toEqual([first, second, end].map((e) => (e.kind === 'records' ? e.txn : null)))
    expect(c.asks()).toEqual([])
  })

  // Answer the app's key query with a record that needs a layout, and check
  // that the query's end waits behind the answer:
  // 1. Log in, and hand the answer to query 9 and its end.
  // 2. Check that the app hears neither.
  // 3. Answer the loader's queries for the row and the layout, and check that
  //    the app hears the answer and then the end.
  it('parks the end of a query behind its answer', () => {
    const s = new Schema()
    const c = new FakeClient()
    Login(s, c)
    const answer = Answer(9n, Txn(Order()))
    expect(H(s, c, answer)).toEqual([])
    expect(H(s, c, End(9n))).toEqual([])
    const row = c.asks()
    expect(H(s, c, AppmsgAnswer(row[0][0], ROW))).toEqual([])
    const got = H(s, c, LayoutAnswer(c.asks()[0][0], ORDER_ID))
    expect(got.map((e) => (e.kind === 'gwmsg' ? TypeOf(e.msg) : e.kind))).toEqual([x2.x2_Msgtype.GUQueryRecMsg, x2.x2_Msgtype.GUEndRequestMsg])
    expect(got[0]).toEqual(answer)
  })

  // Lose the connection while a key query is out, and check that the loader
  // asks again once /sys/schema opens again:
  // 1. Log in, and hand a record that needs the layout; check that one query
  //    goes out.
  // 2. Lose the connection, and check that the app hears the loss.
  // 3. Log in again, and check that the loader opens /sys/schema no second
  //    time and sends no query before the open answers.
  // 4. Answer the client's re-open, and check that the query goes out again
  //    under a new request id.
  // 5. Answer the new query and the layout's, and check that the record
  //    reaches the app.
  it('asks again after a lost connection', () => {
    const s = new Schema()
    const c = new FakeClient()
    Login(s, c)
    const rec = Records(5n, Txn(Order()))
    expect(H(s, c, rec)).toEqual([])
    const first = c.asks()
    expect(first.length).toBe(1)
    const lost: ClientEvent = { kind: 'disconnected', addr: '', error: 'reset' }
    expect(H(s, c, lost)).toEqual([lost])
    const auth: ClientEvent = { kind: 'authok', user: 'anon', clustername: '', acklevel: 0, hbtimeout: 0, addr: '' }
    expect(H(s, c, auth)).toEqual([auth])
    expect(c.opens).toEqual(['/sys/schema'])
    expect(c.asks()).toEqual([])
    const reopened: ClientEvent = {
      kind: 'opened', rid: OPEN, sid: SCHEMA_SID, eof: 0n, beg: 0n, partBeg: 0n, single: true, reopen: true, write: false, name: '/sys/schema',
    }
    expect(H(s, c, reopened)).toEqual([])
    const second = c.asks()
    expect(second.map((a) => a[1])).toEqual([`appmsg/${APPTYPE}`])
    expect(second[0][0]).not.toBe(first[0][0])
    expect(H(s, c, AppmsgAnswer(second[0][0], ROW))).toEqual([])
    expect(H(s, c, LayoutAnswer(c.asks()[0][0], ORDER_ID))).toEqual([rec])
  })

  // Refuse the loader's open of /sys/schema, and check that every type number
  // is unknown from then on:
  // 1. Log in, and hand a record that needs the layout before the open
  //    answers; check that no query goes out.
  // 2. Refuse the open, and check that the record reaches the app and that the
  //    app hears no refusal.
  // 3. Hand a second record, and check that it reaches the app at once.
  // 4. Check that a field of the record reads as unparsed.
  it('settles every layout unknown when /sys/schema is refused', () => {
    const s = new Schema()
    const c = new FakeClient()
    const auth: ClientEvent = { kind: 'authok', user: 'anon', clustername: '', acklevel: 0, hbtimeout: 0, addr: '' }
    expect(H(s, c, auth)).toEqual([auth])
    const rec = Records(5n, Txn(Order()))
    expect(H(s, c, rec)).toEqual([])
    expect(c.asks()).toEqual([])
    const refused: ClientEvent = { kind: 'gwerror', rid: OPEN, sid: null, reason: 0, text: 'permission denied' }
    expect(H(s, c, refused)).toEqual([rec])
    const next = Records(5n, Txn(Order()))
    expect(H(s, c, next)).toEqual([next])
    expect(c.asks()).toEqual([])
    expect(F(s, c, Order(), 'qty')).toBe(AbsentText('unparsed'))
  })

  // Answer the query for a layout with a text whose id is not its key, and
  // check that the layout settles unknown:
  // 1. Log in, hand a record, and answer the row's query.
  // 2. Answer the layout's query with a text one comment away from the order
  //    layout, under the order layout's id.
  // 3. Check that the record reaches the app, and that its fields read as
  //    unparsed.
  it('settles a layout unknown whose text has another id', () => {
    const s = new Schema()
    const c = new FakeClient()
    Login(s, c)
    const rec = Records(5n, Txn(Order()))
    expect(H(s, c, rec)).toEqual([])
    expect(H(s, c, AppmsgAnswer(c.asks()[0][0], ROW))).toEqual([])
    const other = ORDER.replace('comment:""', 'comment:other')
    expect(H(s, c, LayoutAnswer(c.asks()[0][0], ORDER_ID, other))).toEqual([rec])
    expect(F(s, c, Order(), 'qty')).toBe(AbsentText('unparsed'))
  })

  // Answer the query for a type number with records that settle no layout,
  // and check that the number settles unknown:
  // 1. Log in, hand a record, and answer the query with a row that names
  //    another type number.  Check that the record reaches the app, that no
  //    query asks for a layout, and that its fields read as unparsed.
  // 2. On a second loader, answer the query with a key that is no appmsg/<type>
  //    key, and check that the record still waits.
  // 3. End the query, and check that the record reaches the app.
  it('settles a type number unknown on a bad row or key', () => {
    const s = new Schema()
    const c = new FakeClient()
    Login(s, c)
    const rec = Records(5n, Txn(Order()))
    expect(H(s, c, rec)).toEqual([])
    const row = ROW.replace(`type:${APPTYPE}`, `type:${APPTYPE + 1}`)
    expect(H(s, c, AppmsgAnswer(c.asks()[0][0], row))).toEqual([rec])
    expect(c.asks()).toEqual([])
    expect(F(s, c, Order(), 'qty')).toBe(AbsentText('unparsed'))
    const s2 = new Schema()
    const c2 = new FakeClient()
    Login(s2, c2)
    expect(H(s2, c2, rec)).toEqual([])
    const ask = c2.asks()[0][0]
    expect(H(s2, c2, AppmsgAnswer(ask, ROW, `appmsg/0${APPTYPE}`))).toEqual([])
    expect(H(s2, c2, End(ask))).toEqual([rec])
  })

  // Read the fields of an order once its layout settles, and check each value
  // as the C++ x2read prints it in atf_x2cli.AppmsgField:
  // 1. Settle the order layout.
  // 2. Check that qty, price, symbol, ioc and user read as x2read prints them,
  //    that side reads as missing, and that qty asked as a string reads as a
  //    mismatch.
  // 3. Check that a keyed message wrapping the order reads @key and qty.
  // 4. Cut the order to 20 bytes, and check that qty still reads and that
  //    price, symbol and user, which lie past the message end, read as
  //    unparsed.
  it('reads the fields of an order by its layout', () => {
    const s = new Schema()
    const c = new FakeClient()
    Login(s, c)
    const rec = Records(5n, Txn(Order()))
    expect(H(s, c, rec)).toEqual([])
    expect(H(s, c, AppmsgAnswer(c.asks()[0][0], ROW))).toEqual([])
    expect(H(s, c, LayoutAnswer(c.asks()[0][0], ORDER_ID))).toEqual([rec])
    const order = Order()
    expect(F(s, c, order, 'qty')).toBe('lib_x2cli.Fieldval  kind:int  absent:none  i:-5  d:0  str:""')
    expect(F(s, c, order, 'price')).toBe('lib_x2cli.Fieldval  kind:int  absent:none  i:1234567890123  d:0  str:""')
    expect(F(s, c, order, 'symbol')).toBe('lib_x2cli.Fieldval  kind:string  absent:none  i:0  d:0  str:AB')
    expect(F(s, c, order, 'ioc')).toBe('lib_x2cli.Fieldval  kind:bool  absent:none  i:1  d:0  str:""')
    expect(F(s, c, order, 'user')).toBe('lib_x2cli.Fieldval  kind:int  absent:none  i:9  d:0  str:""')
    expect(F(s, c, order, 'side')).toBe(AbsentText('missing'))
    expect(s.field(c as unknown as Client, order, 'qty', FieldkindEnum.string).absent.value).toBe(AbsentEnum.mismatch)
    const keyed = Enc(x2.KeyedMsg_Encode, new x2.KeyedMsg(undefined, undefined, 'k1', order))
    expect(F(s, c, keyed, '@key')).toBe('lib_x2cli.Fieldval  kind:string  absent:none  i:0  d:0  str:k1')
    expect(F(s, c, keyed, 'qty')).toBe('lib_x2cli.Fieldval  kind:int  absent:none  i:-5  d:0  str:""')
    const cut = Order(20)
    expect(F(s, c, cut, 'qty')).toBe('lib_x2cli.Fieldval  kind:int  absent:none  i:-5  d:0  str:""')
    for (const path of ['price', 'symbol', 'user']) {
      expect(F(s, c, cut, path)).toBe(AbsentText('unparsed'))
    }
  })

  // Read headers by name out of a header block that holds bytes of 0x80 and
  // above, and check that each reads as its bytes, as lib_x2cli's field.cpp
  // reads them:
  // 1. Wrap an order in a HeadersMsg whose block holds a header x-big with a
  //    value of 200 bytes, whose u32 length holds the byte 0xc8, then a header
  //    prïx with the value €5, then a header tail with the value z.
  // 2. Check that @x-big reads as its 200 bytes, that @prïx reads as €5, and
  //    that @tail and @TAIL read as z.
  // 3. Check that @none reads as missing.
  it('reads a header block that holds bytes of 0x80 and above', () => {
    const s = new Schema()
    const c = new FakeClient()
    const big = 'v'.repeat(200)
    const msg = Headers([['x-big', big], ['prïx', '€5'], ['tail', 'z']], Order())
    const str = (path: string) => {
      const v = s.field(c as unknown as Client, msg, path)
      return [v.kind.value, v.absent.value, v.str]
    }
    expect(str('@x-big')).toEqual([FieldkindEnum.string, AbsentEnum.none, big])
    expect(str('@prïx')).toEqual([FieldkindEnum.string, AbsentEnum.none, '€5'])
    expect(str('@tail')).toEqual([FieldkindEnum.string, AbsentEnum.none, 'z'])
    expect(str('@TAIL')).toEqual([FieldkindEnum.string, AbsentEnum.none, 'z'])
    expect(F(s, c, msg, '@none')).toBe(AbsentText('missing'))
  })

  // Miss a type number, meet it again within a second and after one, and
  // check that only the later record asks again, as lib_x2cli.AppmsgReask
  // checks:
  // 1. Log in, hand a record of fetch 5, and end its query with no row.  Check
  //    that the record reaches the app.
  // 2. Hand a record of fetch 6 within the second, and check that it reaches
  //    the app at once and that no query goes out.
  // 3. Move the clock a second on, hand a record of fetch 7, and check that
  //    the app hears nothing and that a query asks for appmsg/<type> again.
  // 4. Answer it with the row and the layout, and check that the record
  //    reaches the app and its qty reads.
  it('asks again for a type number a second after its miss', () => {
    const now = vi.spyOn(Date, 'now').mockReturnValue(1000000)
    try {
      const s = new Schema()
      const c = new FakeClient()
      Login(s, c)
      const first = Records(5n, Txn(Order()))
      expect(H(s, c, first)).toEqual([])
      expect(H(s, c, End(c.asks()[0][0]))).toEqual([first])
      const early = Records(6n, Txn(Order()))
      expect(H(s, c, early)).toEqual([early])
      expect(c.asks()).toEqual([])
      now.mockReturnValue(1001000)
      const late = Records(7n, Txn(Order()))
      expect(H(s, c, late)).toEqual([])
      const again = c.asks()
      expect(again.map((a) => a[1])).toEqual([`appmsg/${APPTYPE}`])
      expect(H(s, c, AppmsgAnswer(again[0][0], ROW))).toEqual([])
      expect(H(s, c, LayoutAnswer(c.asks()[0][0], ORDER_ID))).toEqual([late])
      expect(F(s, c, Order(), 'qty')).toBe('lib_x2cli.Fieldval  kind:int  absent:none  i:-5  d:0  str:""')
    } finally {
      now.mockRestore()
    }
  })

  // Hand the loader a record of two type numbers, end the query of the first as
  // unknown while the record waits, and check that the record does not ask for
  // the first again, but a later record does (lib_x2cli.SchemaWalkResume, steps
  // 5-7).  The test moves the clock, so the record's arrival is 3 seconds back
  // and the first entry's unknown state 2 seconds back when the second query ends:
  // 1. With a cap of 2 and the clock held still, hand a record of two fresh type
  //    numbers, and check that the app hears nothing and two queries go out.
  // 2. Move the clock a second on and end the query of the first.  Check that
  //    the app hears nothing.
  // 3. Move the clock two seconds on and end the query of the second.  Check
  //    that the record reaches the app and that no query goes out.
  // 4. Hand a record of the first number.  Check that the app hears nothing and
  //    that one query asks for the first number again.
  // 5. End that query, and check that the record reaches the app.
  it('asks again for a schema only when it settled before the record came', () => {
    const now = vi.spyOn(Date, 'now').mockReturnValue(1000000)
    try {
      const s = new Schema(2)
      const c = new WideClient()
      Login(s, c)
      const rec = Records(30n, Txn(Order(33, 5100), Order(33, 5101)))
      expect(H(s, c, rec)).toEqual([])
      const asks = c.asks()
      expect(asks).toHaveLength(2)
      now.mockReturnValue(1001000)
      expect(H(s, c, End(asks[0][0]))).toEqual([])
      now.mockReturnValue(1003000)
      expect(H(s, c, End(asks[1][0]))).toEqual([rec])
      expect(c.asks()).toEqual([])
      const next = Records(31n, Txn(Order(33, 5100)))
      expect(H(s, c, next)).toEqual([])
      const again = c.asks()
      expect(again.map((a) => a[1])).toEqual([asks[0][1]])
      expect(H(s, c, End(again[0][0]))).toEqual([next])
    } finally {
      now.mockRestore()
    }
  })

  // Settle a layout unknown by a gateway error or by an end, hand a later record
  // that names it, and check that the loader asks again only after the error
  // (lib_x2cli.SchemaGet: the again rule, FSchema.answered).  Per case:
  // 1. With the clock held still, hand a record of an order and answer its
  //    appmsg query with the row of the order layout.  Check that the layout's
  //    query goes out.
  // 2. Fail that query with a gwerror, or end it with no record.  Check that
  //    the record reaches the app.
  // 3. Move the clock two seconds on and hand a record of an order.  Check
  //    that, after the error, the app hears nothing and the layout's query
  //    goes out again, and that, after the end, the record reaches the app at
  //    once and no query goes out.
  it.each([false, true])('asks again for a layout whose query failed, not one that ended (answered %s)', (answered) => {
    const now = vi.spyOn(Date, 'now').mockReturnValue(1000000)
    try {
      const s = new Schema()
      const c = new FakeClient()
      Login(s, c)
      const first = Records(40n, Txn(Order()))
      expect(H(s, c, first)).toEqual([])
      expect(H(s, c, AppmsgAnswer(c.asks()[0][0], ROW))).toEqual([])
      const layoutAsk = c.asks()
      expect(layoutAsk.map((a) => a[1])).toEqual([ORDER_ID])
      const settle: ClientEvent = answered
        ? End(layoutAsk[0][0])
        : { kind: 'gwerror', rid: layoutAsk[0][0], sid: null, reason: 0, text: 'timeout' }
      expect(H(s, c, settle)).toEqual([first])
      now.mockReturnValue(1002000)
      const next = Records(41n, Txn(Order()))
      if (answered) {
        expect(H(s, c, next)).toEqual([next])
        expect(c.asks()).toEqual([])
      } else {
        expect(H(s, c, next)).toEqual([])
        expect(c.asks().map((a) => a[1])).toEqual([ORDER_ID])
      }
    } finally {
      now.mockRestore()
    }
  })

  // Load layouts by the rules of lib_x2prot's OpenacrLayoutMaybe, and check
  // how their fields read:
  // 1. Settle a layout of the order with a computed field, and check that the
  //    computed field reads as a mismatch, as lib_x2cli's field.cpp reads it,
  //    and that qty still reads.
  // 2. On a second loader, settle a layout of the order of type 0, and check
  //    that qty reads as unparsed.
  // 3. On a third loader, settle a layout whose second row is no
  //    gendb.msgfield row, and check that qty reads as unparsed.
  it('loads a layout by the rules of OpenacrLayoutMaybe', () => {
    const computed = ORDER + `gendb.msgfield  msgfield:${ORDER_NAME}/total  fldtype:cppfunc  arg:i64  offset:0  width:0  aux:0\n`
    const zero = ORDER.replace('type:2004', 'type:0')
    const foreign = ORDER.replace('\n', '\ndmmeta.field  field:x\n')
    const qty = 'lib_x2cli.Fieldval  kind:int  absent:none  i:-5  d:0  str:""'
    for (const [text, total, want] of [
      [computed, AbsentText('mismatch'), qty],
      [zero, AbsentText('unparsed'), AbsentText('unparsed')],
      [foreign, AbsentText('unparsed'), AbsentText('unparsed')],
    ]) {
      const s = new Schema()
      const c = new FakeClient()
      Login(s, c)
      const rec = Records(5n, Txn(Order()))
      const id = LayoutId(text)
      expect(H(s, c, rec)).toEqual([])
      expect(H(s, c, AppmsgAnswer(c.asks()[0][0], ROW.replace(ORDER_ID, id)))).toEqual([])
      expect(H(s, c, LayoutAnswer(c.asks()[0][0], id, text))).toEqual([rec])
      expect(F(s, c, Order(), 'total')).toBe(total)
      expect(F(s, c, Order(), 'qty')).toBe(want)
    }
  })
})

describe('lib_x2cli layout store', () => {
  // Refuse the store's open of /sys/schema, and check that the store
  // registers its layouts without publishing and swallows the refusal:
  // 1. Log in, and check that the store opens /sys/schema and the app hears
  //    the login.
  // 2. Refuse the open with a gateway error, and check that the app hears
  //    nothing.
  // 3. End the open, and check that the app hears nothing, that the store
  //    registered the order layout once and published nothing.
  // 4. On a second store, answer the open for write and end it, and check
  //    that the store publishes and registers nothing yet.
  it('registers without publishing when the write open is refused', () => {
    const auth: ClientEvent = { kind: 'authok', user: 'anon', clustername: '', acklevel: 0, hbtimeout: 0, addr: '' }
    const store = new LayoutStore(ORDER)
    const c = new StoreClient()
    expect(store.handle(c as unknown as Client, auth)).toEqual([auth])
    expect(c.opens).toEqual(['/sys/schema'])
    const refused: ClientEvent = { kind: 'gwerror', rid: OPEN, sid: null, reason: 0, text: 'permission denied' }
    expect(store.handle(c as unknown as Client, refused)).toEqual([])
    const end: ClientEvent = { kind: 'openend', rid: OPEN, retcode: 0, text: '' }
    expect(store.handle(c as unknown as Client, end)).toEqual([])
    expect(c.registered).toEqual([ORDER])
    expect(c.published).toBe(0)
    const store2 = new LayoutStore(ORDER)
    const c2 = new StoreClient()
    expect(store2.handle(c2 as unknown as Client, auth)).toEqual([auth])
    const opened: ClientEvent = {
      kind: 'opened', rid: OPEN, sid: SCHEMA_SID, eof: 0n, beg: 0n, partBeg: 0n, single: true, reopen: false, write: true, name: '/sys/schema',
    }
    expect(store2.handle(c2 as unknown as Client, opened)).toEqual([])
    expect(store2.handle(c2 as unknown as Client, end)).toEqual([])
    expect(c2.published).toBe(1)
    expect(c2.registered).toEqual([])
  })

  // Wait for /sys/schema to commit with a fetch, and check that the store
  // registers only once that fetch ends well:
  // 1. Log in at acklevel 2, answer the open for write, and check that the
  //    store publishes once.
  // 2. Answer the sync with eof 5, and check that the store fetches [4, 5) of
  //    /sys/schema at acklevel 2, sends no watch, and registers nothing.
  // 3. Hand the fetch's record and its end with retcode 0, and check that the
  //    app hears neither, that the store registers the order layout once and
  //    lets /sys/schema go.
  it('registers once its fetch of the last record ends', () => {
    const store = new LayoutStore(ORDER)
    const c = new StoreClient()
    const h = (e: ClientEvent) => store.handle(c as unknown as Client, e)
    expect(h(StoreAuth(2))).toEqual([StoreAuth(2)])
    expect(h(WriteOpened())).toEqual([])
    expect(c.published).toBe(1)
    expect(h(SyncEnd(5n))).toEqual([])
    expect(c.reads).toEqual([[SCHEMA_SID, 4n, 5n, 2]])
    expect(c.sent).toEqual([])
    expect(c.registered).toEqual([])
    const rid = c.next - 1n
    expect(h(Records(rid, Txn(Order())))).toEqual([])
    expect(c.registered).toEqual([])
    expect(h({ kind: 'fetchend', rid, retcode: 0, text: '' })).toEqual([])
    expect(c.registered).toEqual([ORDER])
    expect(c.closes).toBe(1)
  })

  // Hand the store eof reports while it waits, and check that each reaches
  // the app untouched and registers nothing:
  // 1. Log in at acklevel 2, answer the open for write, and answer the sync
  //    with eof 5.
  // 2. Hand a GUEofMsg of /sys/schema at eof 5 under the request id of the
  //    store's fetch, and one under the app's request id 7.
  // 3. Check that the app hears both, and that the store registers nothing.
  it('passes every eof report to the app', () => {
    const store = new LayoutStore(ORDER)
    const c = new StoreClient()
    const h = (e: ClientEvent) => store.handle(c as unknown as Client, e)
    h(StoreAuth(2))
    h(WriteOpened())
    h(SyncEnd(5n))
    for (const rid of [c.next - 1n, 7n]) {
      const eof: ClientEvent = {
        kind: 'gwmsg', msg: Enc(x2.GUEofMsg_Encode, new x2.GUEofMsg(AppRid(rid), new x2.StreamId(SCHEMA_SID), 2, 5n, 5n)),
      }
      expect(h(eof)).toEqual([eof])
    }
    expect(c.registered).toEqual([])
  })

  // End the store's fetch with an error, and check that the store registers
  // nothing until a later fetch ends well:
  // 1. Log in, answer the open for write, and answer the sync with eof 5.
  // 2. End the fetch with retcode 1, and check that the app hears nothing,
  //    that the store registers nothing and keeps /sys/schema.
  // 3. Answer the reopen for write and its sync with eof 6, and check that the
  //    store publishes again and fetches [5, 6).
  // 4. End that fetch with retcode 0 and no record, and check that the store
  //    registers nothing.
  it('registers nothing on a fetch that ends badly', () => {
    const store = new LayoutStore(ORDER)
    const c = new StoreClient()
    const h = (e: ClientEvent) => store.handle(c as unknown as Client, e)
    h(StoreAuth(1))
    h(WriteOpened())
    h(SyncEnd(5n))
    const rid = c.next - 1n
    h(Records(rid, Txn(Order())))
    expect(h({ kind: 'fetchend', rid, retcode: 1, text: 'lost' })).toEqual([])
    expect(c.registered).toEqual([])
    expect(c.closes).toBe(0)
    h(WriteOpened(5n))
    expect(c.published).toBe(2)
    h(SyncEnd(6n))
    expect(c.reads.map((r) => [r[1], r[2]])).toEqual([[4n, 5n], [5n, 6n]])
    expect(h({ kind: 'fetchend', rid: c.next - 1n, retcode: 0, text: '' })).toEqual([])
    expect(c.registered).toEqual([])
  })

  // Refuse the store's fetch with a gateway error alone, as the client ends a
  // refused fetch, and check that the store keeps the error and fetches again:
  // 1. Log in, open /sys/schema for write and answer the sync with eof 5.
  // 2. Refuse the fetch with a gwerror under its request id, and check that
  //    the app hears nothing and nothing registers.
  // 3. Answer the open again and its sync with eof 6, and check that the store
  //    fetches [5, 6).
  // 4. Deliver the record and end that fetch with retcode 0, and check that the
  //    store registers.
  it('fetches again after a refused fetch', () => {
    const store = new LayoutStore(ORDER)
    const c = new StoreClient()
    const h = (e: ClientEvent) => store.handle(c as unknown as Client, e)
    h(StoreAuth(1))
    h(WriteOpened())
    h(SyncEnd(5n))
    const rid = c.next - 1n
    expect(h({ kind: 'gwerror', rid, sid: null, reason: 0, text: 'refused' })).toEqual([])
    expect(c.registered).toEqual([])
    h(WriteOpened(5n))
    h(SyncEnd(6n))
    expect(c.reads.map((r) => [r[1], r[2]])).toEqual([[4n, 5n], [5n, 6n]])
    const again = c.next - 1n
    h(Records(again, Txn(Order())))
    h({ kind: 'fetchend', rid: again, retcode: 0, text: '' })
    expect(c.registered.length).toBe(1)
  })

  // Answer the store's sync with eof 0, as when the gateway took none of its
  // records, and check that the store registers at once:
  // 1. Log in and open /sys/schema for write.
  // 2. Answer the sync with eof 0.
  // 3. Check that the store reads nothing, registers and lets /sys/schema go.
  it('registers at once on a sync answer of eof 0', () => {
    const store = new LayoutStore(ORDER)
    const c = new StoreClient()
    const h = (e: ClientEvent) => store.handle(c as unknown as Client, e)
    h(StoreAuth(1))
    h(WriteOpened())
    h(SyncEnd(0n))
    expect(c.reads).toEqual([])
    expect(c.registered.length).toBe(1)
    expect(c.closes).toBe(1)
  })
})
