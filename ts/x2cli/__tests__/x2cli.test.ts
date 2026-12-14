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
// Source: ts/x2cli/__tests__/x2cli.test.ts
//

// The x2cli library (lib_x2cli/x2cli.ts), called as the Client calls it.
// Each case makes the app's requests and hands it the gateway's answers in an
// order that a conformance comptest (atf_x2cli) leaves to timing, and checks
// the frames the library sends the gateway, the events it sends the app and
// the refusals its calls return, as the x2cli contract (txt/x2/x2cli.md) has
// them.
import { describe, it, expect } from 'vitest'
import * as x2 from '../../gen/x2_gen'
import * as algo from '../../gen/algo_gen'
import * as lib_x2prot from '../../gen/lib_x2prot_gen'
import { CLI_ID_BASE } from '../../lib_x2cli/x2cli'
import { RawRecord } from '../../lib_x2cli/client'
import { Cli, Sid, AppRid, View, Enc, TypeOf } from './cli'

describe('lib_x2cli x2cli', () => {
  // Name the cluster the gateway must announce, and check that an answer for
  // another cluster ends the library before the login goes out, as lib_x2cli
  // ends with cluster_mismatch:
  // 1. Set env prod, dial, and answer the connect as cluster dev.
  // 2. Check that the library sends no UGAuthMsg, ends Unauthorized, and keeps
  //    dev as the announced cluster.
  // 3. Do it again with an answer as prod, and check that the login goes out.
  it.each([['dev', false], ['prod', true]])('sends the login only to the env it names (announced %s)', (announced, login) => {
    const c = new Cli()
    c.cli.cfg.env = 'prod'
    c.cli.cfg.token = 'tok'
    c.call((x) => x.start())
    c.call((x) => x.dialed(true))
    const signature = new algo.Signature(lib_x2prot.Client_Signature)
    c.gw(x2.GUConnectMsg_Encode, new x2.GUConnectMsg(0, 10, signature, new x2.Protover(x2.Nsversion_major, x2.Nsversion_minor), new algo.Uuid(), undefined, undefined, undefined, announced))
    expect(c.types().includes(x2.x2_Msgtype.UGAuthMsg)).toBe(login)
    expect(c.types().includes(x2.x2_Msgtype.UAEndedMsg)).toBe(!login)
    expect(c.cli.announced).toBe(login ? null : 'dev')
  })

  // Answer the login unavailable, a valid credential the cluster admits no
  // login for now, and check that the library takes it as a lost connection:
  // 1. Start with one gateway and conn_max_retry 1, and answer the login
  //    unavailable.  Check the hangup, UADisconnectedMsg and the next dial, and
  //    no UAEndedMsg.
  // 2. Answer the next login with success, and check UAAuthOkMsg.
  // 3. Do it again with a second unavailable, and check that the pass spent
  //    the budget: UAEndedMsg Gateway_unreachable, not Unauthorized.
  it.each([
    [x2.AuthStatusEnum.success, x2.x2_Msgtype.UAAuthOkMsg],
    [x2.AuthStatusEnum.unavailable, x2.x2_Msgtype.UAEndedMsg],
  ])('takes an unavailable login as a lost connection (then status %s)', (last, want) => {
    const c = new Cli()
    c.cli.cfg.conn_max_retry = 1
    const answer = (status: x2.AuthStatusEnum) => {
      c.call((x) => x.dialed(true))
      const signature = new algo.Signature(lib_x2prot.Client_Signature)
      c.gw(x2.GUConnectMsg_Encode, new x2.GUConnectMsg(0, 10, signature, new x2.Protover(x2.Nsversion_major, x2.Nsversion_minor), new algo.Uuid()))
      c.gw(x2.GUAuthMsg_Encode, new x2.GUAuthMsg(new x2.AuthStatus(status), '', '', ''))
    }
    c.call((x) => x.start())
    answer(x2.AuthStatusEnum.unavailable)
    const types = c.types()
    expect(types[0]).toBe('hangup')
    expect(types).toContain(x2.x2_Msgtype.UADisconnectedMsg)
    expect(types).not.toContain(x2.x2_Msgtype.UAEndedMsg)
    expect(types[types.length - 1]).toBe('dial')
    answer(last)
    expect(c.types()).toContain(want)
    if (want === x2.x2_Msgtype.UAEndedMsg) {
      const ended = c.frames().find((f) => TypeOf(f) === x2.x2_Msgtype.UAEndedMsg)!
      expect(x2.UAEndedMsg_Decode(View(ended), 0).reason.value).toBe(x2.ReasonEnum.Gateway_unreachable)
    }
  })

  // Release an append open that a login sent again, refuse it, and check that
  // the app hears neither the refusal nor the open's end, whether the refusal
  // is an error and an end under the open's id or the end alone, as atf_fault
  // sends it:
  // 1. Open /s for read and end the open, then open it for append and answer
  //    the open, with its end lost in a cut.
  // 2. Log in again, and check that the x2cli library sends the append open
  //    again and a read reopen.
  // 3. Release the append open, and refuse it under its id.
  // 4. Check that each of these steps sends no frame.
  // 5. Answer and end the read reopen, and check that the app hears it as a
  //    reopen of the read open, of the read role.
  // 6. Publish, and check that the x2cli library refuses the publish why 7,
  //    read only, since the write role lapsed with the refused open.
  it.each([true, false])('keeps quiet about a released open that a refusal ends (error first: %s)', (error) => {
    const c = new Cli()
    c.call((x) => x.start())
    c.login()
    const read = AppRid(1n)
    const append = AppRid(2n)
    c.open(read, x2.OpenmodeEnum.read)
    c.answer(read, false)
    c.end(read)
    c.open(append, x2.OpenmodeEnum.append)
    c.answer(append, true)
    c.call((x) => x.lost())
    const opens = c.login()
    expect(opens.map((o) => [o.request_id.value, o.mode.value])).toEqual([
      [2n, x2.OpenmodeEnum.append],
      [CLI_ID_BASE, x2.OpenmodeEnum.read],
    ])
    c.release(append)
    expect(c.types()).toEqual([])
    if (error) {
      c.gw(x2.GUErrorMsg_Encode, new x2.GUErrorMsg(append, new x2.Reason(x2.ReasonEnum.Unauthorized), 'refused'))
      expect(c.types()).toEqual([])
    }
    c.end(append)
    expect(c.types()).toEqual([])
    c.answer(opens[1].request_id, false)
    const opened = x2.UAOpenedMsg_Decode(View(c.frames()[0]), 0)
    expect([c.types(), opened.request_id.value, opened.reopen, opened.write]).toEqual([[x2.x2_Msgtype.UAOpenedMsg], 1n, true, false])
    c.end(opens[1].request_id)
    expect(c.types()).toEqual([])
    const refused = c.call((x) => x.publish(Sid(), 0n, RawRecord('a0')))
    expect([c.types(), refused]).toEqual([[], { why: x2.Refusal_why_Enum.read_only, seq: 0n }])
  })

  // Release an open, and check that the close the x2cli library then sends of
  // /s is told when the app held the stream, and quiet when only the answer of
  // the released open opened it:
  // 1. When the app holds the stream (held), open /s for read, answer and end
  //    the open, and release it.
  // 2. Otherwise open /s for append, release the open before its answer, and
  //    check that its answer sends no frame.  Then end the open.
  // 3. Check that the last call sends a close of /s and no event.
  // 4. Answer the close userreq, and check that the app hears UAClosedMsg
  //    exactly when it held the stream.
  it.each([false, true])('tells the close of a stream only when the app held it (held: %s)', (held) => {
    const c = new Cli()
    c.call((x) => x.start())
    c.login()
    const id = AppRid(1n)
    if (held) {
      c.open(id, x2.OpenmodeEnum.read)
      c.answer(id, false)
      c.end(id)
      c.release(id)
    } else {
      c.open(id, x2.OpenmodeEnum.append)
      c.release(id)
      c.answer(id, true)
      expect(c.types()).toEqual([])
      c.end(id)
    }
    expect(c.types()).toEqual([x2.x2_Msgtype.UGCloseStreamMsg])
    c.gw(x2.GUCloseStreamMsg_Encode, new x2.GUCloseStreamMsg(Sid(), new x2.Closereason(x2.ClosereasonEnum.userreq)))
    expect(c.types()).toEqual(held ? [x2.x2_Msgtype.UAClosedMsg] : [])
  })

  // Make requests before start(), on a running library, and after leave(),
  // and check that each call returns its refusal at once and makes nothing:
  // 1. Before start(), check that an open is refused why 1 and that
  //    readPause() is taken.
  // 2. Start, and check that the library orders a dial.
  // 3. Before the login, check that a publish of a stream the library does
  //    not hold is refused why 3, naming its seq, and a send() why 2.
  // 4. Leave, and check that the library orders a hangup, tells the app
  //    UAEndedMsg, and refuses a sync why 1.
  it('returns each refusal from the call, and makes nothing for it', () => {
    const c = new Cli()
    expect([c.open(AppRid(1n), x2.OpenmodeEnum.read), c.types()]).toEqual([{ why: x2.Refusal_why_Enum.not_running, seq: 0n }, []])
    expect(c.call((x) => x.readPause(true))).toBeUndefined()
    expect([c.call((x) => x.start()), c.types()]).toEqual([undefined, ['dial']])
    expect([c.call((x) => x.publish(Sid(), 5n, RawRecord('a'))), c.types()]).toEqual([{ why: x2.Refusal_why_Enum.unknown, seq: 5n }, []])
    const cmd = Enc(x2.UGCmdMsg_Encode, new x2.UGCmdMsg(AppRid(2n), undefined, 'x'))
    expect([c.call((x) => x.send(cmd)), c.types()]).toEqual([{ why: x2.Refusal_why_Enum.not_open, seq: 0n }, []])
    expect([c.call((x) => x.leave()), c.types()]).toEqual([undefined, ['hangup', x2.x2_Msgtype.UAEndedMsg]])
    expect([c.call((x) => x.sync(Sid())), c.types()]).toEqual([{ why: x2.Refusal_why_Enum.not_running, seq: 0n }, []])
  })

  // Reopen a writer at an eof below what the producer published, and check
  // that the library refuses a publish past the reopen's eof and sends one at
  // it, so no record goes out at a position the gateway would drop:
  // 1. Open /s in lane mode, answer it at eof 0, and publish records 0 and 1.
  // 2. Lose the connection, log in again, and answer the reopen at eof 1;
  //    check that the app hears a reopen of the write role.
  // 3. Check that a publish at seqno 2 is refused why 8, naming seqno 2, and
  //    sends nothing.
  // 4. Check that a publish at seqno 1, the reopen's eof, goes out as a
  //    Seqmsg at seqno 1.
  it('refuses a publish past the eof of a reopen, and sends one at it', () => {
    const c = new Cli()
    c.call((x) => x.start())
    c.login()
    const id = AppRid(1n)
    c.open(id, x2.OpenmodeEnum.lane)
    c.answer(id, true, 0n)
    c.end(id)
    expect(c.call((x) => x.publish(Sid(), 0n, new Uint8Array([...RawRecord('a'), ...RawRecord('b')])))).toBeUndefined()
    c.call((x) => x.lost())
    const opens = c.login()
    expect(opens.map((o) => o.request_id.value)).toEqual([CLI_ID_BASE])
    c.answer(opens[0].request_id, true, 1n)
    const opened = x2.UAOpenedMsg_Decode(View(c.frames()[0]), 0)
    expect([opened.request_id.value, opened.eof, opened.reopen, opened.write]).toEqual([1n, 1n, true, true])
    expect([c.call((x) => x.publish(Sid(), 2n, RawRecord('c'))), c.types()]).toEqual([{ why: x2.Refusal_why_Enum.past_next, seq: 2n }, []])
    expect([c.call((x) => x.publish(Sid(), 1n, RawRecord('b'))), c.types()]).toEqual([undefined, [x2.x2_Msgtype.Seqmsg]])
    expect(x2.Seqmsg_Decode(View(c.frames()[0]), 0).seq).toBe(1n)
  })
})
