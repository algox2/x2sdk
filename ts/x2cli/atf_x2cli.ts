#!/usr/bin/env -S sh -c 'exec "$(dirname "$0")/node_modules/.bin/tsx" "$0" "$@"'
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
// Source: ts/x2cli/atf_x2cli.ts
//

// The line above runs this file with its package's own tsx from wherever it is
// called, so a test starts it as one program, as it starts the C++ one.
// The TypeScript client's driver for the conformance comptests.  It holds one
// Client to the gateways -gw names, runs one app request per line of stdin, and
// prints each event as one line on stdout, in the words and the format of the
// C++ atf_x2cli (cpp/atf_x2cli), so one comptest drives either.
//
//   atf_x2cli.ts -gw:<host:port>[,<host:port>...] [-token:TOKEN] [-cwd:DIR]
//
// The requests name streams as the opens named them, a name without a leading
// slash under -cwd, and the events print them the same way.  Ids are the app's
// request ids, which the test picks:
//
//   open <id> <mode> <stream> [<replica>]  open STREAM in MODE (read, lane, append)
//   end <id>                               end the open request ID
//   fetch <id> <stream> <beg> [<end>]      read STREAM from BEG to END, or follow its tail
//   abort <id>                             abort the fetch ID
//   pub <stream> <text>...                 publish each TEXT as one record, at the next seqnos
//   fill <stream> <n> <bytes>              publish N records of BYTES bytes each, at the next seqnos
//   replay <stream> <from>                 publish again every record from seqno FROM on
//   seek <stream> <seq>                    publish the next record at seqno SEQ
//   puback <id> <stream> <text>            publish TEXT with an ack under request ID
//   sync <stream>                          ask where STREAM ends
//   close <stream>                         close STREAM
//   cmd <id> <text>...                     send TEXT as an x2 command under request ID, as it is
//   pubtype <stream> <type> <text>         publish one message of the app's type number TYPE, body TEXT
//   appmsg <file>                          register the openacr layout FILE holds
//
// The end of stdin ends the process.  When the Client ends for good, because
// every pass over -gw failed or the gateway refused the login, the driver
// prints ended with the x2.Reason it ended for and exits with code 1.  A reason
// prints as its number.  The x2cli library refuses some requests that
// lib_x2cli carries out, and the call returns the refusal, which prints
// refused.  A pubcredit refusal is the app's to wait out, so the driver
// publishes again from the refused record once PubRoom comes, and holds the
// requests that arrive meanwhile, as an app whose publish blocks.
//
// The driver runs on the JavaScript event loop, as the C++ one runs in
// lib_x2cli's step loop: readline hands it each line of stdin, and the Client
// each event, in the order they arrive, and the driver handles each one to
// completion before the loop takes the next.  request() stands for the C++
// driver's line handler, and event() for its hooks.
import * as fs from 'node:fs';
import * as readline from 'node:readline';
import * as x2 from '../gen/x2_gen';
import { Client, MessagesOf, RawRecord, RawText, TAIL, type ClientEvent } from '../lib_x2cli/client';
import { Parse, ResolveGw } from './x2tool';
import { SsimVal } from '../lib_x2cli/index';
import { SchemaIdText } from '../lib_x2cli/lib_x2prot';

// A stream an open answered: its name, its id, the producer's next seqno after
// a write open, the text of each record published, by seqno, and the seqno a
// pubcredit refusal stopped at while it waits for PubRoom.
interface Stream {
  name: string;
  sid: bigint;
  write: boolean;
  nextSeq: bigint;
  source: string[];
  roomSeq: bigint;
  roomWait: boolean;
}

// KEY and VAL as the C++ driver prints a field of a line: two spaces, the key,
// a colon, and the value as ssim.
function KV(key: string, val: string | number | bigint): string {
  return `  ${key}:${SsimVal(String(val))}`;
}

function Num(word: string | undefined): bigint {
  return word !== undefined && /^[0-9]+$/.test(word) ? BigInt(word) : 0n;
}

class Driver {
  byName = new Map<string, Stream>();
  bySid = new Map<bigint, Stream>();
  appId = new Map<bigint, bigint>(); // the Client's request id -> the test's
  openId = new Map<bigint, bigint>(); // the test's open id -> the Client's
  fetchId = new Map<bigint, bigint>(); // the test's fetch id -> the Client's
  fetchOf = new Map<bigint, Stream>(); // a fetch's stream, by the Client's id
  held: string[] = []; // the requests a pubcredit wait holds, in order
  closedSid: bigint | null = null; // the stream whose close the last event printed from a "writeend"

  constructor(
    readonly c: Client,
    readonly cwd: string,
  ) {}

  print(event: string, ...fields: string[]) {
    process.stdout.write(`atf_x2cli.${event}${fields.join('')}\n`);
  }

  fullName(name: string): string {
    return this.cwd !== '' && !name.startsWith('/') ? `${this.cwd}/${name}` : name;
  }

  shownName(name: string): string {
    return this.cwd !== '' && name.startsWith(`${this.cwd}/`) ? name.slice(this.cwd.length + 1) : name;
  }

  sidName(sid: bigint | null): string {
    const st = sid === null ? undefined : this.bySid.get(sid);
    return st ? this.shownName(st.name) : String(sid);
  }

  refuse(verb: string, name: string) {
    this.print('refused', KV('verb', verb), KV('name', name));
  }

  waiting(): boolean {
    for (const st of this.bySid.values()) {
      if (st.roomWait) {
        return true;
      }
    }
    return false;
  }

  // Run the requests that a pubcredit wait held, in order, while no stream
  // waits.
  release() {
    while (this.held.length > 0 && !this.waiting()) {
      this.request(this.held.shift() as string);
    }
  }

  publish(st: Stream, text: string, verb: string) {
    while (BigInt(st.source.length) <= st.nextSeq) {
      st.source.push('');
    }
    st.source[Number(st.nextSeq)] = text;
    this.send(st, st.nextSeq, verb);
  }

  // Publish the record ST's source holds at seqno SEQ, for the request VERB.  A
  // pubcredit refusal keeps the seqno, and PubRoom publishes again from there;
  // any other refusal prints.
  send(st: Stream, seq: bigint, verb: string) {
    st.nextSeq = seq + 1n;
    if (st.roomWait) {
      return;
    }
    const r = this.c.publish(st.sid, seq, RawRecord(st.source[Number(seq)]));
    if (r) {
      if (r.why === x2.Refusal_why_Enum.no_room) {
        st.roomSeq = seq;
        st.roomWait = true;
      } else {
        this.refuse(verb, this.shownName(st.name));
      }
    }
  }

  writer(name: string | undefined): Stream | undefined {
    const st = this.byName.get(this.fullName(name ?? ''));
    return st && st.write ? st : undefined;
  }

  // Run the request LINE.  A request that arrives while a stream waits for
  // PubRoom waits behind it.
  request(line: string) {
    if (this.waiting()) {
      this.held.push(line);
      return;
    }
    const w = line.split(/\s+/).filter((x) => x !== '');
    const verb = w[0] ?? '';
    const arg = (i: number) => w[i] ?? '';
    switch (verb) {
      case 'open': {
        const mode = arg(2);
        const rid = this.c.open(this.fullName(arg(3)), {
          mode: mode as 'lane' | 'append' | 'read',
          replica: arg(4) !== '' ? arg(4)[0] : 'A',
        });
        if (typeof rid !== 'bigint') {
          this.refuse('open', arg(3));
          break;
        }
        this.appId.set(rid, Num(arg(1)));
        this.openId.set(Num(arg(1)), rid);
        break;
      }
      case 'end': {
        const rid = this.openId.get(Num(arg(1)));
        if (rid === undefined || this.c.closeOpen(rid)) {
          this.refuse('end', arg(1));
        }
        break;
      }
      case 'fetch': {
        const st = this.byName.get(this.fullName(arg(2)));
        if (!st) {
          this.refuse('fetch', arg(2));
          break;
        }
        const flags = new x2.FetchFlags();
        flags.acklevel = 1;
        const rid = this.c.read(st.sid, Num(arg(3)), arg(4) !== '' ? Num(arg(4)) : TAIL, flags);
        if (typeof rid !== 'bigint') {
          this.refuse('fetch', this.shownName(st.name));
          break;
        }
        this.appId.set(rid, Num(arg(1)));
        this.fetchId.set(Num(arg(1)), rid);
        this.fetchOf.set(rid, st);
        break;
      }
      case 'abort': {
        const rid = this.fetchId.get(Num(arg(1)));
        if (rid === undefined || this.c.abort(rid, '')) {
          this.refuse('abort', arg(1));
        }
        break;
      }
      case 'pub':
      case 'fill':
      case 'replay':
      case 'seek': {
        const st = this.writer(arg(1));
        if (!st) {
          this.refuse(verb, arg(1));
        } else if (verb === 'pub') {
          for (const text of w.slice(2)) {
            this.publish(st, text, 'pub');
          }
        } else if (verb === 'fill') {
          for (let i = 0n; i < Num(arg(2)); i++) {
            const letter = String.fromCharCode(97 + Number(st.nextSeq % 26n));
            this.publish(st, letter.repeat(Number(Num(arg(3)))), 'fill');
          }
        } else if (verb === 'replay') {
          for (let seq = Num(arg(2)); seq < BigInt(st.source.length); seq++) {
            this.send(st, seq, 'replay');
          }
        } else {
          // the next record goes at seqno SEQ, as a producer that restarts from
          // an older checkpoint numbers its records from there
          st.nextSeq = Num(arg(2));
        }
        break;
      }
      case 'puback': {
        const st = this.writer(arg(2));
        if (!st) {
          this.refuse('puback', arg(2));
          break;
        }
        const rid = this.c.publishAck(st.sid, RawRecord(w.slice(3).join(' ')));
        if (typeof rid !== 'bigint') {
          this.refuse('puback', this.shownName(st.name));
          break;
        }
        this.appId.set(rid, Num(arg(1)));
        break;
      }
      case 'sync': {
        const st = this.byName.get(this.fullName(arg(1)));
        if (!st || this.c.sync(st.sid)) {
          this.refuse('sync', arg(1));
        }
        break;
      }
      case 'close': {
        const st = this.byName.get(this.fullName(arg(1)));
        if (!st || this.c.close(st.sid)) {
          this.refuse('close', arg(1));
        }
        break;
      }
      case 'cmd': {
        const rid = this.c.requestId();
        const msg = new x2.UGCmdMsg(rid, undefined, w.slice(2).join(' '));
        const buf = new Uint8Array(x2.UGCmdMsg.size() + 3 * msg.payload.length);
        const n = x2.UGCmdMsg_Encode(new DataView(buf.buffer), 0, msg);
        if (this.c.send(buf.subarray(0, n))) {
          this.refuse('cmd', arg(1));
        } else {
          this.appId.set(rid.value, Num(arg(1)));
        }
        break;
      }
      case 'pubtype': {
        // one message of the app's type number, whose body after the header is
        // the text; a replay sends only the records of pub
        const st = this.writer(arg(1));
        if (!st) {
          this.refuse('pubtype', arg(1));
          break;
        }
        const text = new TextEncoder().encode(w.slice(3).join(' '));
        const rec = new Uint8Array(8 + text.length);
        const view = new DataView(rec.buffer);
        view.setUint32(0, Number(Num(arg(2)) & 0xffffffffn), true);
        view.setUint32(4, rec.length, true);
        rec.set(text, 8);
        const seq = st.nextSeq;
        st.nextSeq = seq + 1n;
        if (this.c.publish(st.sid, seq, rec)) {
          this.refuse('pubtype', this.shownName(st.name));
        }
        break;
      }
      case 'appmsg': {
        // a file that does not read is no layout, as lib_x2cli reads an empty
        // text, and the refusal names the file without its directory
        let text = '';
        try {
          text = fs.readFileSync(arg(1) ?? '', 'utf8');
        } catch {
          text = '';
        }
        if (this.c.appmsgRegister(text)) {
          this.refuse('appmsg', (arg(1) ?? '').split('/').pop() ?? '');
        }
        break;
      }
      default:
        this.print('badcmd', KV('line', line));
    }
  }

  // Print the event EV, and keep what the requests after it need.  The C++
  // driver prints the gateway's frames, so a "syncend" and a "writeend" print
  // as the frame that ended the sync or the write role: the answer as synced,
  // and a refusal as the error.  The end of a sync by the write role's end or
  // the Client's prints nothing, as no frame of its own ends it.
  event(ev: ClientEvent) {
    const closedSid = this.closedSid;
    this.closedSid = null;
    switch (ev.kind) {
      case 'authok':
        this.print('auth');
        break;
      case 'disconnected':
        this.print('disconnected');
        break;
      case 'opened': {
        let st = this.byName.get(ev.name);
        if (!st) {
          st = { name: ev.name, sid: ev.sid, write: false, nextSeq: 0n, source: [], roomSeq: 0n, roomWait: false };
          this.byName.set(ev.name, st);
          this.bySid.set(ev.sid, st);
        }
        if (ev.write) {
          st.write = true;
          st.nextSeq = ev.eof;
          st.roomWait = false;
        }
        this.print('opened', KV('request', this.appId.get(ev.rid) ?? 0n), KV('name', this.shownName(ev.name)),
          KV('write', ev.write ? 'Y' : 'N'), KV('eof', ev.eof));
        break;
      }
      case 'openend':
      case 'fetchend':
        this.print('end', KV('request', this.appId.get(ev.rid) ?? 0n), KV('retcode', ev.retcode));
        break;
      case 'records': {
        const st = this.fetchOf.get(ev.rid);
        if (!st) {
          break;
        }
        // a RawMsg prints its text, and any other message its type
        for (const m of MessagesOf(ev, st.sid)) {
          const text = RawText(m.payload);
          const typ = new DataView(m.payload.buffer, m.payload.byteOffset, m.payload.byteLength).getUint32(0, true);
          const field = text !== null ? KV('data', text) : KV('type', typ);
          this.print('record', KV('name', this.shownName(st.name)), KV('seq', m.pos), field);
        }
        break;
      }
      case 'gap':
        this.print('gap', KV('name', this.sidName(ev.sid)), KV('beg', ev.beg), KV('end', ev.end));
        break;
      case 'syncend':
        if (ev.why === x2.UASyncEndMsg_why_Enum.answered) {
          this.print('synced', KV('name', this.sidName(ev.sid)), KV('eof', ev.eof));
        } else if (ev.why === x2.UASyncEndMsg_why_Enum.refused) {
          // the gateway refuses a sync under the default request id
          this.print('error', KV('request', 0n), KV('reason', ev.reason));
        }
        break;
      case 'writeend':
        // a close of the gateway's tells each write open of the stream in a
        // row, and prints once; a preempted close prints as the "closed" that
        // follows it.  A refused write reopen prints under each write open
        if (ev.why === x2.UAWriteEndMsg_why_Enum.closed && ev.closereason !== x2.ClosereasonEnum.preempted) {
          if (closedSid !== ev.sid) {
            this.print('closed', KV('name', this.sidName(ev.sid)), KV('reason', ev.closereason));
          }
          this.closedSid = ev.sid;
        } else if (ev.why === x2.UAWriteEndMsg_why_Enum.refused) {
          this.print('error', KV('request', this.appId.get(ev.rid) ?? 0n), KV('reason', ev.reason));
        }
        break;
      case 'closed':
        this.print('closed', KV('name', this.sidName(ev.sid)), KV('reason', ev.reason));
        break;
      case 'acked':
        this.print('ack', KV('request', this.appId.get(ev.rid) ?? 0n), KV('reason', 0));
        break;
      case 'rejected':
        if (ev.rid !== null && this.appId.has(ev.rid)) {
          this.print('ack', KV('request', this.appId.get(ev.rid) as bigint), KV('reason', ev.reason));
        } else {
          this.print('rejected', KV('name', this.sidName(ev.sid)), KV('seq', ev.beg), KV('reason', ev.reason));
        }
        break;
      case 'pubroom': {
        const st = this.bySid.get(ev.sid);
        if (st && st.roomWait) {
          st.roomWait = false;
          for (let seq = st.roomSeq; seq < BigInt(st.source.length) && !st.roomWait; seq++) {
            this.send(st, seq, 'pub');
          }
        }
        break;
      }
      case 'appmsg':
        this.print('appmsg', KV('schema', SchemaIdText(ev.sid)), KV('local_type', ev.localType), KV('cluster_type', ev.clusterType), KV('error', ev.error));
        break;
      case 'gwerror':
        this.print('error', KV('request', ev.rid !== null ? this.appId.get(ev.rid) ?? 0n : 0n), KV('reason', ev.reason));
        break;
      case 'gwmsg': {
        // a request the client does not format is answered by messages it
        // passes through: a command's output and its end
        const view = new DataView(ev.msg.buffer, ev.msg.byteOffset, ev.msg.byteLength);
        const typ = view.getUint32(0, true);
        if (typ === x2.x2_Msgtype.GUCmdOutputMsg) {
          const out = x2.GUCmdOutputMsg_Decode(view, 0);
          this.print('cmdout', KV('request', this.appId.get(out.request_id.value) ?? 0n), KV('logcat', out.logcat));
        } else if (typ === x2.x2_Msgtype.GUEndRequestMsg) {
          const end = x2.GUEndRequestMsg_Decode(view, 0);
          this.print('end', KV('request', this.appId.get(end.request_id.value) ?? 0n), KV('retcode', end.retcode));
        }
        break;
      }
    }
  }
}

function Main() {
  // the C++ driver's command line; -in names its input, which is stdin here
  const cmd = Parse(process.argv.slice(2), ['gw', 'token', 'cwd', 'in']);
  // a gateway is named as lib_x2cli names one (ResolveGw); a host:port is the
  // native protocol over TCP, which the Client names tcp://
  const gw = ResolveGw(cmd.str('gw', ''), '').map((g) => (g.includes('://') ? g : `tcp://${g}`));
  const token = cmd.str('token', '');
  // as the C++ driver does, a lost connection is dialed again at once, and a
  // dial has ten seconds to connect; the Client counts both in milliseconds
  const c = new Client({ gw, token: token !== '' ? token : undefined, hb: true, pubcredit: true, maxRetry: 6, backoff: 0, timeout: 10000 });
  const d = new Driver(c, cmd.str('cwd', ''));
  c.on((ev) => {
    if (ev.kind === 'ended') {
      d.print('ended', KV('reason', ev.reason));
      // stdout to a pipe is written later, so the process ends once it is out
      process.stdout.write('', () => process.exit(1));
      return;
    }
    d.event(ev);
    d.release();
  });
  const rl = readline.createInterface({ input: process.stdin });
  rl.on('line', (line) => {
    const t = line.trim();
    if (t !== '') {
      d.request(t);
      d.release();
    }
  });
  rl.on('close', () => process.stdout.write('', () => process.exit(0)));
  c.start();
}

Main();
