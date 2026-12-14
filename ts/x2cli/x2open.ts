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
// Source: ts/x2cli/x2open.ts
//

// x2open: one native-protocol session driven line by line from stdin, for a test
// that needs a single session to hold several roles on a stream or to reopen a
// stream under another replica tag -- the shapes x2write, which opens its
// streams once in one mode, cannot take.
//
// The session logs in as anon, since a connection that has not logged in rides
// the gateway's shared pre-login session and holds no roles.  Each stdin line is
// one command, sent once the login is answered:
//   open <lane|append|read> <replica> <path>   open PATH in that mode and tag
//   pub <lane|append> <path> <text>            publish TEXT as one record on the
//                                              handle the matching open answered
// Every answer the gateway sends about a stream -- an open answered, a close,
// an ack, a refusal -- is printed as one line, so a test reads what the session
// was told.  End of stdin closes the session.
import * as ws from 'ws';
import { createInterface } from 'readline';
import { parseArgs } from 'node:util';
import * as x2 from '../gen/x2_gen';
import {
  WsSendAuthAnon,
  WsSendOpenStream,
  WsSendPub,
  nextRequestId,
  processFrames,
  type FrameState,
} from '../lib_x2cli/index';

class X2OpenConn implements FrameState {
  ws: any;
  in_max: number;
  in_buf: Uint8Array;
  in_start: number;
  in_end: number;
  n_msgs: number;

  constructor(url: string) {
    this.ws = new ws.WebSocket(url);
    this.ws.binaryType = 'arraybuffer';
    this.in_max = 1024 * 1024;
    this.in_buf = new Uint8Array(this.in_max);
    this.in_start = 0;
    this.in_end = 0;
    this.n_msgs = 0;
  }
}

const { values } = parseArgs({ options: { gw: { type: 'string' } } });
const gw = values.gw ?? '127.0.0.1:2080';
const url = gw.startsWith('ws://') || gw.startsWith('wss://') ? gw : 'ws://' + gw + '/.well-known/x2';
const conn = new X2OpenConn(url);

// the request id of each open, and the handle each answered open holds, keyed
// by "<mode> <path>" so a publish names the handle the way the test named the open
const open_key = new Map<string, string>();
const handle = new Map<string, x2.StreamId>();
const queue: string[] = [];
let ready = false;
let eof = false;
let closing = false;
const record_buf = new Uint8Array(32768);

// the wire's mode enum for the word a command names
function ModeOf(word: string): x2.Openmode {
  const mode = word === 'lane' ? x2.OpenmodeEnum.lane : word === 'append' ? x2.OpenmodeEnum.append : x2.OpenmodeEnum.read;
  return new x2.Openmode(mode);
}

// Send the one command LINE names.
function Command(line: string) {
  const word = line.split(' ');
  if (word[0] === 'open' && word.length === 4) {
    const request_id = nextRequestId();
    open_key.set(x2.RequestId_Print(request_id), word[1] + ' ' + word[3]);
    WsSendOpenStream(conn.ws, word[3], request_id, ModeOf(word[1]), word[2]);
  } else if (word[0] === 'pub' && word.length >= 4) {
    const stream_id = handle.get(word[1] + ' ' + word[2]);
    if (stream_id) {
      const length = x2.RawMsg_Encode(new DataView(record_buf.buffer), 0, new x2.RawMsg(new TextEncoder().encode(word.slice(3).join(' '))));
      WsSendPub(conn.ws, nextRequestId(), stream_id, record_buf.subarray(0, length));
    } else {
      console.log(`x2open.nohandle  key:${word[1]} ${word[2]}`);
    }
  } else if (line !== '') {
    console.log(`x2open.badcommand  line:${line}`);
  }
}

// Send every queued command once the login is answered, and close the session
// once stdin has ended and nothing is left to send.
function Drain() {
  while (ready && queue.length > 0) {
    Command(queue.shift() as string);
  }
  if (ready && eof) {
    setTimeout(() => {
      closing = true;
      conn.ws.close();
    }, 500);
  }
}

// Print the stream answers in FRAME, one line each and only the fields a test
// can rely on, recording the handle an open answered: the positions an answer
// carries move with whatever else the partition holds.
function OnFrame(view: DataView, start: number, type: number) {
  if (type === x2.x2_Msgtype.GUAuthMsg) {
    ready = true;
    Drain();
  } else if (type === x2.x2_Msgtype.GUOpenStreamResponseMsg) {
    const msg = x2.GUOpenStreamResponseMsg_Decode(view, start);
    const key = open_key.get(x2.RequestId_Print(msg.request_id));
    if (key) {
      handle.set(key, msg.stream_id);
      console.log(`x2open.opened  ${key}`);
    }
  } else if (type === x2.x2_Msgtype.GUCloseStreamMsg) {
    const msg = x2.GUCloseStreamMsg_Decode(view, start);
    console.log(`x2open.closed  reason:${x2.Closereason_Print(msg.reason)}`);
  } else if (type === x2.x2_Msgtype.GUErrorMsg) {
    const msg = x2.GUErrorMsg_Decode(view, start);
    console.log(`x2open.refused  reason:${x2.Reason_Print(msg.reason)}`);
  } else if (type === x2.x2_Msgtype.GUAckMsg) {
    const msg = x2.GUAckMsg_Decode(view, start);
    console.log(`x2open.ack  reason:${x2.Reason_Print(msg.reason)}`);
  }
}

conn.ws.onopen = () => {
  WsSendAuthAnon(conn.ws);
};
// a gateway sends binary frames only (new Uint8Array of a string reads a count),
// and the buffer holds at most in_max bytes of frames not yet taken
conn.ws.onmessage = (message: any) => {
  const binary = message.data instanceof ArrayBuffer;
  const buffer = binary ? new Uint8Array(message.data) : new Uint8Array(0);
  if (binary && conn.in_end + buffer.length > conn.in_max) {
    conn.in_buf.copyWithin(0, conn.in_start, conn.in_end);
    conn.in_end -= conn.in_start;
    conn.in_start = 0;
  }
  if (!binary || conn.in_end + buffer.length > conn.in_max) {
    console.error(`x2open.error  ${binary ? 'a frame past the receive buffer' : 'the gateway sent a frame that is not binary'}`);
    process.exit(1);
  } else {
    conn.in_buf.set(buffer, conn.in_end);
    conn.in_end += buffer.length;
    conn.n_msgs += processFrames(conn, OnFrame);
  }
};
// A close this script did not ask for is the gateway ending the session, which
// a test has to see as a failure rather than as the end of its script.
conn.ws.onclose = () => {
  if (!closing) {
    console.error('x2open.error  the gateway closed the session');
  }
  process.exit(closing ? 0 : 1);
};
conn.ws.onerror = (e: any) => {
  console.error(`x2open.error  ${e.message || e.type}`);
  process.exit(1);
};

const rl = createInterface({ input: process.stdin });
rl.on('line', (line: string) => {
  queue.push(line);
  Drain();
});
rl.on('close', () => {
  eof = true;
  Drain();
});
