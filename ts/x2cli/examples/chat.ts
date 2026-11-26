#!/usr/bin/env -S tsx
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
// Source: ts/x2cli/examples/chat.ts
//

// chat is a chat room on one X2 stream.  It prints the room's history, then
// follows the room and prints each message as it arrives, while it publishes
// each line you type as "<name>: <line>".  When its input ends it waits until
// every message it sent has come back on the room, so the room it printed ends
// with its own last message, and exits.
//
//   pnpm exec tsx examples/chat.ts --gw host:port --name alice [--room path] [--token t]
//
// --gw is the gateway's x2 port, host:port, or a ws://, wss:// or tcp:// URL.
// The chat creates the room's stream when it is missing.
//
// The program runs on the JavaScript event loop, which takes one input at a
// time: an event of the Client, or a line of standard input.  Its state is the
// fields of one Chat, which only its handlers change, and each handler runs to
// completion before the loop takes the next input.
import { createInterface } from 'node:readline';
import { parseArgs } from 'node:util';
import * as x2 from '../../gen/x2_gen';
import { Admin, AdminLostError } from '../../lib_x2cli/admin';
import { Client, MessagesOf, RawRecord, RawText, TAIL, type ClientEvent, type Refusal } from '../../lib_x2cli/client';

// TEXT, a record's text, as a terminal shows it and acts on none of it: a control
// character other than tab, DEL and a C1 control are written as \xHH.
function Shown(text: string): string {
  return text.replace(/[\u0000-\u0008\u000a-\u001f\u007f-\u009f]/g, (c) => '\\x' + c.charCodeAt(0).toString(16).padStart(2, '0'));
}

// One member of the room.
class Chat {
  client: Client;
  admin: Admin;
  room: string;
  name: string;
  creating = false; // the create of the room was sent and has not settled
  open = -1n; // the room's open, in lane mode, which also reads it
  sid = -1n; // the room's stream id, once the open answered
  fetch = -1n; // the read of the room, from position 0 on
  history = 0n; // the room's eof when the open first answered: a record below it is history
  next = 0n; // the seqno the next message takes
  unsent: string[] = []; // the messages typed and not yet published, in order
  pending: string[] = []; // the messages published and not yet back on the room, in order
  inputEnded = false; // standard input ended

  constructor(client: Client, room: string, name: string) {
    this.client = client;
    this.admin = new Admin(client);
    this.room = room;
    this.name = name;
  }

  // Take one event of the Client.
  event(ev: ClientEvent) {
    if (ev.kind === 'authok' && this.open < 0n && !this.creating) {
      // the first login creates the room, then opens it; the client opens it
      // again after a lost connection
      this.creating = true;
      this.admin.createStream(this.room).then(
        () => this.created(),
        (err) => this.createFailed(err),
      );
    } else if (ev.kind === 'opened' && ev.rid === this.open) {
      this.opened(ev);
    } else if (ev.kind === 'records' && ev.rid === this.fetch) {
      this.records(ev);
    } else if (ev.kind === 'writeend' && ev.rid === this.open) {
      this.fail(`the room's write role ended: ${ev.text}`);
    } else if (ev.kind === 'gwerror' && (ev.rid === this.open || ev.rid === this.fetch)) {
      this.fail(`the gateway refused the room: ${ev.text}`);
    } else if (ev.kind === 'openend' && ev.rid === this.open && this.sid < 0n) {
      this.fail(`no stream matches ${this.room}`);
    } else if (ev.kind === 'fetchend' && ev.rid === this.fetch) {
      this.fail(`the read of the room ended: ${ev.text}`);
    } else if (ev.kind === 'ended' && ev.reason === x2.ReasonEnum.Success) {
      process.exit(0);
    } else if (ev.kind === 'ended') {
      this.fail(`the client ended, reason ${ev.reason}`);
    }
  }

  // The room exists: open it in lane mode, which also reads it.
  created() {
    this.creating = false;
    this.open = this.must(this.client.open(this.room, { mode: 'lane' }));
  }

  // The create of the room failed.  A create lost with the connection is sent
  // again on the next "authok"; any other error ends the program.
  createFailed(err: Error) {
    this.creating = false;
    if (!(err instanceof AdminLostError)) {
      this.fail(`the room was not created: ${err.message}`);
    }
  }

  // The room opened, at first or again after a lost connection.  The first
  // answer's eof is where history ends, and it starts the read of the whole
  // room from position 0.  Every answer says where the next message goes.  A message that has
  // not come back may have landed before the connection dropped, or not: the
  // room is a lane, whose eof counts every member's messages, so the chat has
  // no way to tell.  It sends such a message again from the eof, and a message
  // that landed then appears twice, which a chat room can live with.
  opened(ev: Extract<ClientEvent, { kind: 'opened' }>) {
    if (this.sid < 0n) {
      this.sid = ev.sid;
      this.history = ev.eof;
      this.fetch = this.must(this.client.read(ev.sid, 0n, TAIL));
    }
    this.next = ev.eof;
    this.unsent = [...this.pending, ...this.unsent];
    this.pending = [];
    this.publish();
  }

  // Print each message of a record of the room.  A message past history that
  // equals the oldest pending one is this chat's own coming back.
  records(ev: Extract<ClientEvent, { kind: 'records' }>) {
    for (const msg of MessagesOf(ev, this.sid)) {
      const text = RawText(msg.payload) ?? '';
      console.log(Shown(text));
      if (msg.pos >= this.history && this.pending[0] === text) {
        this.pending.shift();
      }
    }
    this.leaveMaybe();
  }

  // Take one line of standard input as a message.
  line(line: string) {
    if (line !== '') {
      this.unsent.push(`${this.name}: ${line}`);
      this.publish();
    }
  }

  // Standard input ended.
  end() {
    this.inputEnded = true;
    this.leaveMaybe();
  }

  // Publish every unsent message at the next seqnos, once the room is open.  A
  // publish refused while the connection is down waits for the room's next
  // "opened", which publishes again.
  publish() {
    if (this.sid >= 0n && this.unsent.length > 0) {
      const ref = this.client.publish(this.sid, this.next, this.unsent.map(RawRecord));
      if (ref === undefined) {
        this.next += BigInt(this.unsent.length);
        this.pending.push(...this.unsent);
        this.unsent = [];
      }
    }
  }

  // Leave the room once the input ended and every message came back.
  leaveMaybe() {
    if (this.inputEnded && this.unsent.length === 0 && this.pending.length === 0) {
      this.client.leave();
    }
  }

  // The request id R, or the end of the program when the client refused the
  // request.
  must(r: bigint | Refusal): bigint {
    if (typeof r !== 'bigint') {
      this.fail(`the client refused a request, why ${r.why}`);
    }
    return r as bigint;
  }

  // End the program with WHY.
  fail(why: string) {
    console.error(`chat: ${why}`);
    process.exit(1);
  }
}

function main() {
  const { values } = parseArgs({
    options: {
      gw: { type: 'string', default: '' },
      room: { type: 'string', default: '/public/chat' },
      name: { type: 'string' },
      token: { type: 'string' },
    },
  });
  if (!values.name) {
    console.error('chat: --name is required');
    process.exit(2);
  }
  const gw = values.gw.includes('://') ? values.gw : 'tcp://' + values.gw;
  const client = new Client({ gw, token: values.token, hb: true });
  const chat = new Chat(client, values.room, values.name);
  client.on((ev) => chat.event(ev));
  const input = createInterface({ input: process.stdin });
  input.on('line', (line) => chat.line(line));
  input.on('close', () => chat.end());
  client.start();
}

main();
