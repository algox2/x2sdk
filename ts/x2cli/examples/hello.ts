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
// Source: ts/x2cli/examples/hello.ts
//

// hello writes one message to an X2 stream and reads the whole stream back.
// It is the first program of the tutorials: connect, create a stream, publish,
// read, leave.
//
//   pnpm exec tsx examples/hello.ts --gw host:port [--msg text] [--stream path] [--token t]
//
// --gw is the gateway's x2 port, host:port, or a ws://, wss:// or tcp:// URL.
// The program creates the stream when it is missing.
import { parseArgs } from 'node:util';
import * as x2 from '../../gen/x2_gen';
import { Admin } from '../../lib_x2cli/admin';
import { Client, RawRecord, RawText } from '../../lib_x2cli/client';
import { Reader } from '../../lib_x2cli/reader';
import { openWriter } from '../../lib_x2cli/writer';

async function hello(client: Client, stream: string, msg: string) {
  // wait for the gateway to accept the login, then create the stream; a
  // create of a stream that exists succeeds
  await client.next((ev) => ev.kind === 'authok');
  const admin = new Admin(client);
  await admin.createStream(stream);
  admin.close();

  // publish one record, and ask where the stream ends once it holds the record
  const writer = await openWriter(client, stream);
  await writer.publish([RawRecord(msg)]);
  const eof = await writer.sync();
  writer.close();

  // read the stream from position 0 up to that end
  const reader = new Reader(client, stream, () => [0n, eof]);
  for (let m = await reader.next(); m !== null; m = await reader.next()) {
    console.log(RawText(m.payload) ?? `<${m.payload.length} bytes>`);
  }
}

function main() {
  const { values } = parseArgs({
    options: {
      gw: { type: 'string', default: '' },
      stream: { type: 'string', default: '/public/hello' },
      msg: { type: 'string', default: 'hello from TypeScript' },
      token: { type: 'string' },
    },
  });
  if (!values.gw) {
    console.error('hello: --gw is required');
    process.exit(2);
  }
  const gw = values.gw.includes('://') ? values.gw : 'tcp://' + values.gw;
  // maxRetry 0 dials each gateway once, so a wrong address ends the program
  const client = new Client({ gw, token: values.token, maxRetry: 0 });
  client.on((ev) => {
    if (ev.kind === 'ended' && ev.reason !== x2.ReasonEnum.Success) {
      console.error(`hello: the client ended, reason ${x2.ReasonEnum[ev.reason] ?? ev.reason}${ev.error ? ': ' + ev.error : ''}`);
      process.exit(1);
    }
  });
  client.start();
  hello(client, values.stream, values.msg).then(
    () => client.leave(),
    (err) => {
      console.error(`hello: ${err.message}`);
      process.exit(1);
    },
  );
}

main();
