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
// Source: ts/x2cli/__tests__/appmsg.test.ts
//

// The app type numbers of the x2cli library, driven by gateway frames, and the
// rules of lib_x2prot they rest on.  The conformance comptests
// atf_x2cli.Appmsg and atf_x2cli.AppmsgField check the rest against lib_x2cli.
import { describe, it, expect } from 'vitest'
import * as x2 from '../../gen/x2_gen'
import * as ams from '../../gen/ams_gen'
import { Appmsg_type_Enum } from '../../gen/x2db_gen'
import { ReadUuid } from '../../lib_x2cli/algo_lib'
import {
  AppmsgKeyMaybe,
  GetSchemaId,
  OpenacrFieldMaybe,
  OpenacrLayoutMaybe,
  OpenacrMsgMaybe,
  ReadAppmsgType,
  ReadMsg,
  ReadMsgfield,
  SchemaIdText,
} from '../../lib_x2cli/lib_x2prot'
import { AppRid, Cli, Enc, Sid, TypeOf, View } from './cli'

const ORDER = ams.SampMengNewOrderReqMsg_Openacr
const ORDER_ID = '88a362a7-18a1-d740-702f-3a23d1de1f8c'
const OTHER = 'gendb.msg  ctype:ams.OtherAppMsg  payloadhdr:ams.MsgHeader  type:2004  len:12  comment:""\n'

// The commands that the last call of C sent the gateway.
function Cmds(c: Cli): x2.UGCmdMsg[] {
  return c
    .frames()
    .filter((f) => TypeOf(f) === x2.x2_Msgtype.UGCmdMsg)
    .map((f) => x2.UGCmdMsg_Decode(View(f), 0))
}

// The UAAppmsgMsg events that the last call of C told the app.
function Appmsgs(c: Cli): x2.UAAppmsgMsg[] {
  return c
    .frames()
    .filter((f) => TypeOf(f) === x2.x2_Msgtype.UAAppmsgMsg)
    .map((f) => x2.UAAppmsgMsg_Decode(View(f), 0))
}

// Hand C an output line TEXT of command ID on LOGCAT.
function Output(c: Cli, id: x2.RequestId, logcat: string, text: string) {
  c.gw(x2.GUCmdOutputMsg_Encode, new x2.GUCmdOutputMsg(id, new ams.ProcId(), undefined, logcat, text))
}

// A 12-byte message of type number TYP.
function Order(typ = 2004): Uint8Array {
  const ret = new Uint8Array(12)
  const view = new DataView(ret.buffer)
  view.setUint32(0, typ, true)
  view.setUint32(4, 12, true)
  return ret
}

// The type number of the message at byte AT of BUF.
function TypeAt(buf: Uint8Array, at: number): number {
  return new DataView(buf.buffer, buf.byteOffset).getUint32(at, true)
}

// Start C, register the order layout, log in, and return the ask.
function Ask(c: Cli): x2.RequestId {
  c.call((x) => x.start())
  expect(c.call((x) => x.appmsgRegister(ORDER))).toBeUndefined()
  expect(Cmds(c)).toEqual([])
  c.login()
  const sent = Cmds(c)
  expect(sent.map((m) => m.payload)).toEqual([`appmsg ${ORDER_ID} -create`])
  return sent[0].request_id
}

describe('lib_x2prot', () => {
  // Compute the id of the order layout, and check that it is the id the C++
  // x2write printed for the same rows, and that a uuid reads back as
  // algo::Uuid reads it.
  it('computes the schema id as C++ does', () => {
    const sid = GetSchemaId(x2.SchemakindEnum.openacr, 'ams.SampMengNewOrderReqMsg', ORDER)
    expect(SchemaIdText(sid)).toBe(ORDER_ID)
    expect(ReadUuid(ORDER_ID)).toEqual(sid)
    expect(ReadUuid('-' + ORDER_ID.replace(/-/g, '').toUpperCase())).toEqual(sid)
    for (const bad of ['8-8a362a7-18a1-d740-702f-3a23d1de1f8c', ORDER_ID + '-', ORDER_ID.slice(0, -1), '']) {
      expect(ReadUuid(bad)).toBeNull()
    }
  })

  // Read the type numbers of /sys/schema keys and of the office's rows, and
  // check that a key outside the decimal form reads nothing.
  it('reads appmsg keys and type numbers', () => {
    expect(AppmsgKeyMaybe('appmsg/2147483648')).toBe(Appmsg_type_Enum.first)
    for (const key of ['appmsg/', 'appmsg/01', 'appmsg/4294967296', ORDER_ID]) {
      expect(AppmsgKeyMaybe(key)).toBeNull()
    }
    expect(ReadAppmsgType('first')).toBe(Appmsg_type_Enum.first)
    expect(ReadAppmsgType('2147483653')).toBe(0x80000005)
  })

  // Check layouts against the rules of lib_x2prot's OpenacrLayoutMaybe, with
  // the C++ texts:
  // 1. Check that the order layout passes.
  // 2. Check that a layout of type 0 and one of type 0x80000000 are refused
  //    for their type.
  // 3. Check that a computed field passes OpenacrFieldMaybe, and a fixed field
  //    past the message end does not.
  // 4. Check that a second row that is no gendb.msgfield row, and a field row
  //    of another ctype, are refused.
  it('checks a layout as C++ does', () => {
    expect(OpenacrLayoutMaybe('ams.SampMengNewOrderReqMsg', ORDER)[1]).toBe('')
    const zero = 'gendb.msg  ctype:ams.Zero  payloadhdr:ams.MsgHeader  type:0  len:12  comment:""\n'
    expect(OpenacrMsgMaybe('ams.Zero', zero)[1]).toBe("ams.Zero has type 0, and an app's own type lies between 1 and 2147483647, below the cluster's range")
    const high = 'gendb.msg  ctype:ams.High  payloadhdr:ams.MsgHeader  type:2147483648  len:12  comment:""\n'
    expect(OpenacrLayoutMaybe('ams.High', high)[1]).toBe(
      "ams.High has type 2147483648, and an app's own type lies between 1 and 2147483647, below the cluster's range",
    )
    const msg = ReadMsg(OTHER)!
    const computed = ReadMsgfield('gendb.msgfield  msgfield:ams.OtherAppMsg/sum  fldtype:cppfunc  arg:u32  offset:0  width:0  aux:0')!
    expect(OpenacrFieldMaybe(msg, computed)).toBe('')
    const past = ReadMsgfield('gendb.msgfield  msgfield:ams.OtherAppMsg/user  fldtype:fixed  arg:u32  offset:10  width:4  aux:0')!
    expect(OpenacrFieldMaybe(msg, past)).toBe('ams.OtherAppMsg/user spans bytes 10 to 14, outside bytes 8 to 12 of ams.OtherAppMsg')
    expect(OpenacrLayoutMaybe('ams.OtherAppMsg', OTHER + 'dmmeta.field  field:ams.OtherAppMsg/user\n')[1]).toBe(
      'a row after the first is no gendb.msgfield row',
    )
    const foreign = 'gendb.msgfield  msgfield:ams.Order/user  fldtype:fixed  arg:u32  offset:8  width:4  aux:0\n'
    expect(OpenacrLayoutMaybe('ams.OtherAppMsg', OTHER + foreign)[1]).toBe('the row of ams.Order/user lays out another ctype than ams.OtherAppMsg')
  })
})

describe('lib_x2cli appmsg', () => {
  // Register a layout before the login, answer its ask, and check that the app
  // hears it once:
  // 1. Register the order layout, and check that no command goes out until the
  //    login, which sends one appmsg -create of its id.
  // 2. Answer with the x2db.appmsg row the office prints for the first number,
  //    type:first, and check that one UAAppmsgMsg carries it.
  // 3. Answer the status line and the end, and check that neither reaches the
  //    app.
  it('settles a layout once', () => {
    const c = new Cli()
    const ask = Ask(c)
    Output(c, ask, 'stdout', `x2db.appmsg  appmsg:${ORDER_ID}  type:first  ctype:ams.SampMengNewOrderReqMsg`)
    expect(Appmsgs(c).map((m) => [m.local_type, m.cluster_type, m.error])).toEqual([[2004, Appmsg_type_Enum.first, '']])
    Output(c, ask, 'stdout', 'x2rest.Cmdstat  status:0  lines:1')
    expect(c.types()).toEqual([])
    c.end(ask)
    expect(c.types()).toEqual([])
  })

  // Lose the connection while an ask is out, and check that the next login asks
  // again under another id, and that an answer to the first ask reaches the app
  // as a UAGwMsg:
  // 1. Register the order layout and log in.
  // 2. Lose the connection, and log in again; check that a second ask goes out
  //    under a new id.
  // 3. Answer the first ask, and check that it reaches the app as UAGwMsg.
  it('asks again at the next login', () => {
    const c = new Cli()
    const first = Ask(c)
    c.call((x) => x.lost())
    c.login()
    const second = Cmds(c)
    expect(second.length).toBe(1)
    expect(second[0].request_id.value).not.toBe(first.value)
    Output(c, first, 'stderr', 'late')
    expect(c.types()).toEqual([x2.x2_Msgtype.UAGwMsg])
  })

  // Refuse layouts, and check each refusal:
  // 1. Refuse the order layout on stderr twice and end the ask, and check that
  //    one UAAppmsgMsg carries the first line.
  // 2. Register a second layout of type 2004, and check that it is refused at
  //    once, naming the first, with no ask.
  // 3. On another client, end an ask with no output, and check that the end
  //    refuses it.
  // 4. Check that a text with no gendb.msg row is refused why 3.
  it('refuses a layout', () => {
    const c = new Cli()
    const ask = Ask(c)
    Output(c, ask, 'stderr', 'appmsg: no layout')
    const got = Appmsgs(c)
    Output(c, ask, 'stderr', 'a second line')
    got.push(...Appmsgs(c))
    c.end(ask)
    got.push(...Appmsgs(c))
    expect(got.map((m) => m.error)).toEqual(['appmsg: no layout'])
    c.call((x) => x.appmsgRegister(OTHER))
    const other = Appmsgs(c)
    expect(other.length).toBe(1)
    expect(other[0].error.startsWith('ams.SampMengNewOrderReqMsg registered type 2004 already, under layout ')).toBe(true)
    expect(Cmds(c)).toEqual([])
    const c2 = new Cli()
    c2.end(Ask(c2))
    expect(Appmsgs(c2).map((m) => m.error)).toEqual(['the office gave the layout no type number'])
    expect(c2.call((x) => x.appmsgRegister('no layout here'))?.why).toBe(x2.Refusal_why_Enum.unknown)
  })

  // Answer an ask with a stderr line from another office ahead of the writer's
  // row, and check that the row settles the layout:
  // 1. Register the order layout and log in.
  // 2. Answer with a timeout of node 1's office on stderr, and check that the
  //    app hears nothing.
  // 3. Answer with the writer's x2db.appmsg row, and check that one UAAppmsgMsg
  //    carries the number and no refusal.
  // 4. End the ask, and check that the app hears nothing more.
  it('settles a layout on the row after a stderr line', () => {
    const c = new Cli()
    const ask = Ask(c)
    Output(c, ask, 'stderr', 'timed out: at x2txn-1-0 appmsg')
    expect(Appmsgs(c)).toEqual([])
    Output(c, ask, 'stdout', `x2db.appmsg  appmsg:${ORDER_ID}  type:first  ctype:ams.SampMengNewOrderReqMsg`)
    expect(Appmsgs(c).map((m) => [m.cluster_type, m.error])).toEqual([[Appmsg_type_Enum.first, '']])
    c.end(ask)
    expect(Appmsgs(c)).toEqual([])
  })

  // Register a layout the office refused, register it again, and check that
  // the second registration asks again and a library refusal does not:
  // 1. Register the order layout and log in, and end its ask with a stderr
  //    line, as the office's refusal.  Check that one UAAppmsgMsg carries it.
  // 2. Register the same text again, and check that a second appmsg -create
  //    goes out under a new id.
  // 3. Answer it with the x2db.appmsg row, and check that a second UAAppmsgMsg
  //    carries the number and no refusal.
  // 4. Register a layout of type 0, then the same text again, and check that
  //    the second registration tells nothing and asks nothing.
  it('asks again when a refused layout registers again', () => {
    const c = new Cli()
    const ask = Ask(c)
    Output(c, ask, 'stderr', 'timed out: no ack for a type record')
    c.end(ask)
    expect(Appmsgs(c).map((m) => m.error)).toEqual(['timed out: no ack for a type record'])
    c.call((x) => x.appmsgRegister(ORDER))
    const again = Cmds(c)
    expect(again.map((m) => m.payload)).toEqual([`appmsg ${ORDER_ID} -create`])
    expect(again[0].request_id.value).not.toBe(ask.value)
    Output(c, again[0].request_id, 'stdout', `x2db.appmsg  appmsg:${ORDER_ID}  type:2147483653`)
    expect(Appmsgs(c).map((m) => [m.cluster_type, m.error])).toEqual([[0x80000005, '']])
    const zero = 'gendb.msg  ctype:ams.Zero  payloadhdr:ams.MsgHeader  type:0  len:12  comment:""\n'
    c.call((x) => x.appmsgRegister(zero))
    expect(Appmsgs(c).length).toBe(1)
    c.call((x) => x.appmsgRegister(zero))
    expect(c.types()).toEqual([])
  })

  // Register layouts whose type numbers lie outside the app's numbers, and
  // check that each is refused at once with no ask:
  // 1. Register a layout of type 0 and one of type 0x80000000.
  // 2. Check that each is told once, refused with the range in its text, and
  //    that no command goes out after the login.
  it('refuses a type outside the app numbers', () => {
    const c = new Cli()
    c.call((x) => x.start())
    const got: x2.UAAppmsgMsg[] = []
    for (const text of [
      'gendb.msg  ctype:ams.Zero  payloadhdr:ams.MsgHeader  type:0  len:8  comment:""\n',
      'gendb.msg  ctype:ams.High  payloadhdr:ams.MsgHeader  type:2147483648  len:8  comment:""\n',
    ]) {
      c.call((x) => x.appmsgRegister(text))
      got.push(...Appmsgs(c))
    }
    expect(got.map((m) => m.error)).toEqual([
      "ams.Zero has type 0, outside the app's numbers 1 to 2147483647",
      "ams.High has type 2147483648, outside the app's numbers 1 to 2147483647",
    ])
    c.login()
    expect(Cmds(c)).toEqual([])
  })

  // Publish messages of a registered layout, and check that the client refuses
  // them until the layout settles and then sends them with the cluster's
  // number, the message inside a keyed message too:
  // 1. Open a writer, and register the order layout.
  // 2. Publish an order, and check that it is refused why 9.
  // 3. Settle the layout with 0x80000005, publish the order and a keyed message
  //    wrapping one, and publish one with an ack.  Check that each goes out
  //    with 0x80000005 inside, and that the app's bytes keep 2004.
  // 4. Fetch the stream, hand the client a record of the two sent messages, and
  //    check that the app reads them under 2004 again.
  // Publish a payload of 300,000 orders after the layout settles, and check
  // that the call returns a refusal or nothing and throws no RangeError:
  // 1. Open a writer, register the order layout and settle it.
  // 2. Publish one payload holding 300,000 orders.
  // 3. Check that the call returns, and that the first order went out with the
  //    cluster's number.
  it('publishes a payload of any record count', () => {
    const c = new Cli()
    const ask = Ask(c)
    const open = AppRid(1n)
    c.open(open, x2.OpenmodeEnum.lane)
    c.answer(open, true, 0n)
    c.end(open)
    Output(c, ask, 'stdout', `x2db.appmsg  appmsg:${ORDER_ID}  type:2147483653`)
    c.frames()
    const n = 300000
    const payload = new Uint8Array(12 * n)
    for (let k = 0; k < n; k++) {
      payload.set(Order(), 12 * k)
    }
    expect(() => c.call((x) => x.publish(Sid(), 0n, payload))).not.toThrow()
    const sent = c.frames().filter((f) => TypeOf(f) === x2.x2_Msgtype.Seqmsg)
    expect(sent.length).toBeGreaterThan(0)
    expect(TypeAt(x2.Seqmsg_Decode(View(sent[0]), 0).payload, 0)).toBe(0x80000005)
  })

  it('translates a publish and a record', () => {
    const c = new Cli()
    const ask = Ask(c)
    const open = AppRid(1n)
    c.open(open, x2.OpenmodeEnum.lane)
    c.answer(open, true, 0n)
    c.end(open)
    expect(c.call((x) => x.publish(Sid(), 0n, Order()))?.why).toBe(x2.Refusal_why_Enum.unsettled)
    Output(c, ask, 'stdout', `x2db.appmsg  appmsg:${ORDER_ID}  type:2147483653`)
    const keyed = Enc(x2.KeyedMsg_Encode, new x2.KeyedMsg(undefined, undefined, 'k1', Order()))
    const app = new Uint8Array([...Order(), ...keyed])
    const kept = app.slice()
    expect(c.call((x) => x.publish(Sid(), 0n, app))).toBeUndefined()
    expect(app).toEqual(kept)
    const sent = c.frames().map((f) => x2.Seqmsg_Decode(View(f), 0).payload)
    expect(sent.length).toBe(2)
    expect(TypeAt(sent[0], 0)).toBe(0x80000005)
    expect(TypeAt(sent[1], sent[1].length - 12)).toBe(0x80000005)
    expect(c.call((x) => x.publishAck(AppRid(9n), Sid(), Order()))).toBeUndefined()
    const pub = x2.UGPubMsg_Decode(View(c.frames()[0]), 0)
    expect(TypeAt(pub.record, 0)).toBe(0x80000005)
    c.call((x) => x.fetch(AppRid(2n), Sid(), 0n, 2n, new x2.FetchFlags()))
    const payload = new Uint8Array([...sent[0], ...sent[1]])
    const txn = new x2.Txnmsg(Sid(), 0n, 0n, 0n, 0, 0, undefined, undefined, 2, payload)
    c.call((x) => x.frame(Enc(x2.Txnmsg_Encode, txn)))
    const recs = c.frames().filter((f) => TypeOf(f) === x2.x2_Msgtype.UARecordsMsg)
    expect(recs.length).toBe(1)
    const got = x2.Txnmsg_Decode(View(x2.UARecordsMsg_Decode(View(recs[0]), 0).txnmsg), 0).payload
    expect(TypeAt(got, 0)).toBe(2004)
    expect(TypeAt(got, got.length - 12)).toBe(2004)
  })

  // Answer a query with records of a settled layout, and check that the app
  // reads them under its own number, as lib_x2cli's AppmsgIn hands them:
  // 1. Register the order layout and settle it with 0x80000005.
  // 2. Answer query 3 with two records: one of an order and a keyed message
  //    wrapping one, and one of a message of 0x80000009, a number the app did
  //    not register.
  // 3. Check that one UAGwMsg carries the answer, that both orders read 2004,
  //    and that the message of 0x80000009 keeps its number.
  it('translates a query answer', () => {
    const c = new Cli()
    const ask = Ask(c)
    Output(c, ask, 'stdout', `x2db.appmsg  appmsg:${ORDER_ID}  type:2147483653`)
    const keyed = Enc(x2.KeyedMsg_Encode, new x2.KeyedMsg(undefined, undefined, 'k1', Order(0x80000005)))
    const first = new Uint8Array([...Order(0x80000005), ...keyed])
    const txn1 = Enc(x2.Txnmsg_Encode, new x2.Txnmsg(Sid(), 0n, 0n, 0n, 0, 0, undefined, undefined, 2, first))
    const txn2 = Enc(x2.Txnmsg_Encode, new x2.Txnmsg(Sid(), 1n, 1n, 0n, 0, 0, undefined, undefined, 1, Order(0x80000009)))
    c.gw(x2.GUQueryRecMsg_Encode, new x2.GUQueryRecMsg(AppRid(3n), new Uint8Array([...txn1, ...txn2])))
    const msgs = c.frames().filter((f) => TypeOf(f) === x2.x2_Msgtype.UAGwMsg)
    expect(msgs.length).toBe(1)
    const answer = x2.GUQueryRecMsg_Decode(View(x2.UAGwMsg_Decode(View(msgs[0]), 0).msg), 0)
    expect(answer.request_id.value).toBe(3n)
    const got1 = x2.Txnmsg_Decode(View(answer.rec.subarray(0, txn1.length)), 0).payload
    const got2 = x2.Txnmsg_Decode(View(answer.rec.subarray(txn1.length)), 0).payload
    expect(TypeAt(got1, 0)).toBe(2004)
    expect(TypeAt(got1, got1.length - 12)).toBe(2004)
    expect(TypeAt(got2, 0)).toBe(0x80000009)
  })
})
