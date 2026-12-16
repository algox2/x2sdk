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
// Target: tssamp_synth (custom) -- The samp_synth sample: a step sequencer that every browser tab shares over X2
// Source: ts/samp_synth/src/room.ts
//

// A room of the sequencer: one X2 stream, /public/synth/<room>, that every tab
// in the room reads from its first record and writes on.
//
// A record of the room is one edit, a RawMsg whose text is the JSON
// {"k":<key>,"v":<value>}, with a value from 0 to 1.  The room skips a record
// whose value is out of that range, since any tab may write the stream and
// every later reader reads what it wrote.  The room's state is the last value of every key,
// taken over the records in stream order: last writer wins per key.  The grid
// writes the keys cell/<track>/<step>, and the audio module writes knob/<name>
// and tempo, with no change here.
//
// Each tab reads the stream from position 0 and follows its tail, and applies
// every record as it arrives.  A tab applies its own edit only when the edit
// comes back on the stream, so every tab applies one order and reaches one
// state, with no server code.  The log of every edit read so far stays in
// memory, so a tab rebuilds the state as of any earlier position by applying
// a prefix of the log.
//
// The room runs on the JavaScript event loop beside the page.  Its fields
// change only in its listener on the Client and in its calls, and each
// listener notifies the page through onChange.
import * as x2 from '../../gen/x2_gen'
import { Client, MessagesOf, RawRecord, RawText, TAIL, type ClientEvent } from '../../lib_x2cli/client'
import { openWriter, ReopenedError, type Writer } from '../../lib_x2cli/writer'

// One edit of the room, at position POS of its stream.
export interface Edit {
  pos: bigint
  k: string
  v: number
}

// The directory that holds every room's stream.
export const ROOT = '/public/synth'

// The state that the first N edits of LOG make: the last value of each key.
export function StateAt(log: Edit[], n: number): Map<string, number> {
  const ret = new Map<string, number>()
  for (let i = 0; i < n && i < log.length; i++) {
    ret.set(log[i].k, log[i].v)
  }
  return ret
}

// The record frame of edit K=V.
function EditRecord(k: string, v: number): Uint8Array {
  return RawRecord(JSON.stringify({ k, v }))
}

// Whether the room applies an edit of value V: a number from 0 to 1.
function ValueQ(v: unknown): boolean {
  return typeof v === 'number' && v >= 0 && v <= 1
}

// The edit that the record frame PAYLOAD at POS carries, or null for a record
// that is no edit, or whose value is no number from 0 to 1.
function EditOf(payload: Uint8Array, pos: bigint): Edit | null {
  let ret: Edit | null = null
  try {
    const rec = JSON.parse(RawText(payload) ?? '')
    if (typeof rec.k === 'string' && ValueQ(rec.v)) {
      ret = { pos, k: rec.k, v: rec.v }
    }
  } catch {
    ret = null
  }
  return ret
}

// The URL of the gateway that serves this page: the page's own origin, at
// /.well-known/x2, which the dev server or x2ui's nginx relays.
export function SameOriginGw(): string {
  return `${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}/.well-known/x2`
}

export type RoomStatus = 'connecting' | 'live' | 'offline' | 'failed'

export class Room {
  readonly client: Client
  readonly name: string
  readonly path: string
  log: Edit[] = [] // every edit read, in stream order
  state = new Map<string, number>() // the last value of every key, over the whole log
  pending = new Map<string, number>() // this tab's edits published and not yet back, by key
  status: RoomStatus = 'connecting'
  why = '' // why the room failed
  #writer: Writer | null = null
  #fetch = -1n // the read of the stream, from position 0 on
  #joining = false // a login started the join, and the join has not failed
  #listeners: Array<() => void> = []

  // The room NAME, on a Client that dials the gateway GW.
  constructor(name: string, gw: string = SameOriginGw()) {
    this.name = name
    this.path = `${ROOT}/${name}`
    this.client = new Client({ gw, hb: true })
    this.client.on((ev) => this.#event(ev))
  }

  // Call FN after every change of the room's fields.  Returns the call that stops it.
  onChange(fn: () => void): () => void {
    this.#listeners = [...this.#listeners, fn]
    return () => {
      this.#listeners = this.#listeners.filter((l) => l !== fn)
    }
  }

  // Dial the gateway.  The first login joins the room, and a login after a
  // join that a lost connection stopped joins again.
  start() {
    this.client.start()
  }

  // Publish EDITS, each a key and its value, on the room in one publish.  The
  // state changes when each edit comes back on the stream, in the order the
  // stream gives it among every tab's edits.  An edit whose value the room
  // skips on the way back goes out, and the tab waits for none of it.
  edit(edits: Array<[string, number]>) {
    if (this.#writer) {
      for (const [k, v] of edits) {
        if (ValueQ(v)) {
          this.pending.set(k, v)
        }
      }
      this.#publish(edits.map(([k, v]) => EditRecord(k, v)))
      this.#notify()
    }
  }

  // Publish RECORDS on the room.  After a lost connection the writer reopens
  // the stream and refuses the next publish with ReopenedError, so publish
  // the records again at the reopen's eof.  Any other refusal fails the room.
  #publish(records: Uint8Array[]) {
    this.#writer.publish(records).catch((e) => (e instanceof ReopenedError ? this.#publish(records) : this.#fail(String(e))))
  }

  // Write the state that the first N edits make to the new room NAME, one edit
  // per key, and settle once the stream holds them all.  The tab then opens
  // the new room like any other.  Rejects when room NAME holds records
  // already, and writes nothing to it then.
  async fork(n: number, name: string): Promise<void> {
    const path = `${ROOT}/${name}`
    await CreatePath(this.client, path)
    const writer = await openWriter(this.client, path, 'lane')
    try {
      if (writer.next !== 0n) {
        throw new Error(`room ${name} exists`)
      }
      const edits = [...StateAt(this.log, n)].map(([k, v]) => EditRecord(k, v))
      if (edits.length > 0) {
        await writer.publish(edits)
      }
      await writer.sync()
    } finally {
      writer.close()
    }
  }

  // Take one event of the Client.
  #event(ev: ClientEvent) {
    if (ev.kind === 'authok' && !this.#joining && !this.#writer) {
      this.#joining = true
      this.#join().catch((e) => (e instanceof DisconnectedError ? (this.#joining = false) : this.#fail(String(e))))
    } else if (ev.kind === 'records' && ev.rid === this.#fetch) {
      for (const m of MessagesOf(ev, this.#writer.sid)) {
        this.#apply(EditOf(m.payload, m.pos))
      }
      this.#notify()
    } else if (ev.kind === 'fetchend' && ev.rid === this.#fetch) {
      this.#fail(`the read of the room ended: ${ev.text}`)
    } else if (ev.kind === 'gwerror' && ev.rid !== null && ev.rid === this.#fetch) {
      this.#fail(`the gateway refused the read: ${ev.text}`)
    } else if (ev.kind === 'disconnected' && this.status === 'live') {
      this.status = 'offline'
      this.#notify()
    } else if (ev.kind === 'opened' && ev.reopen && ev.sid === this.#writer?.sid) {
      this.#reopened()
    } else if (ev.kind === 'ended') {
      this.#fail(`the client ended, reason ${ev.reason}`)
    }
  }

  // Make the room's stream if no tab made it yet, open it for writing in lane
  // mode, and read it from position 0 on, following the tail.
  async #join() {
    await CreatePath(this.client, this.path)
    this.#writer = await openWriter(this.client, this.path, 'lane')
    const fetch = this.client.read(this.#writer.sid, 0n, TAIL)
    if (typeof fetch !== 'bigint') {
      throw new Error(`the client refused the read, why ${fetch.why}`)
    }
    this.#fetch = fetch
    this.status = 'live'
    this.#notify()
  }

  // Take the reopen of the room's stream after a lost connection.  A lane
  // publish that went out on the dead connection may never reach the stream,
  // and its writer says nothing of it, so the tab stops waiting for every
  // edit it sent before the reopen.  An edit that did reach the stream still
  // comes back and changes the state.
  #reopened() {
    this.pending.clear()
    if (this.status === 'offline') {
      this.status = 'live'
    }
    this.#notify()
  }

  // Apply EDIT, a record read off the stream, to the log and the state.  An
  // edit of a key this tab waits for, with the value it sent, is its own
  // edit coming back.
  #apply(edit: Edit | null) {
    if (edit) {
      this.log.push(edit)
      this.state.set(edit.k, edit.v)
      if (this.pending.get(edit.k) === edit.v) {
        this.pending.delete(edit.k)
      }
    }
  }

  // Fail the room for WHY; the first failure stands.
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

// The connection dropped while a command waited for its answer.  The Client
// sends no command again after a reconnect, so the caller asks again.
export class DisconnectedError extends Error {}

// The text of the error that ends the gateway's refusal TEXT of the room
// PATH.
export function RefusalText(path: string, text: string): string {
  return `path ${path} -create: ${text}`
}

// Ask the gateway of CLIENT to make the stream PATH, and settle once the
// command ends.  `-p` makes the parent directories, and succeeds when the
// stream exists already, so every tab that joins a room may ask.  Rejects
// with DisconnectedError when the connection drops first.
export function CreatePath(client: Client, path: string): Promise<void> {
  return new Promise((done, fail) => {
    const rid = client.requestId()
    const off = client.on((ev) => {
      const msg = ev.kind === 'gwmsg' ? ev.msg : null
      const view = msg ? new DataView(msg.buffer, msg.byteOffset, msg.byteLength) : null
      if (view && view.getUint32(0, true) === x2.x2_Msgtype.GUEndRequestMsg) {
        const end = x2.GUEndRequestMsg_Decode(view, 0)
        if (end.request_id.value === rid.value) {
          off()
          if (end.retcode === 0) {
            done()
          } else {
            fail(new Error(RefusalText(path, end.text)))
          }
        }
      } else if (ev.kind === 'gwerror' && ev.rid === rid.value) {
        off()
        fail(new Error(RefusalText(path, ev.text)))
      } else if (ev.kind === 'disconnected') {
        off()
        fail(new DisconnectedError(`the connection dropped before ${path} was made`))
      } else if (ev.kind === 'ended') {
        off()
        fail(new Error('the client ended before the path was made'))
      }
    })
    const cmd = new x2.UGCmdMsg(rid, undefined, `path ${path} -create -p`)
    const buf = new Uint8Array(256 + 3 * path.length)
    const ref = client.send(buf.subarray(0, x2.UGCmdMsg_Encode(new DataView(buf.buffer), 0, cmd)))
    if (ref) {
      off()
      fail(new Error(`the client refused the command, why ${ref.why}`))
    }
  })
}
