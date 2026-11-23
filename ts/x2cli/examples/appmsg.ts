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
// Source: ts/x2cli/examples/appmsg.ts
//
// Publish an app's own openacr messages, the orders of
// ams.SampMengNewOrderReqMsg, and read their fields back by the message's
// layout.
//
// The app numbers the message 2004, a number X2 or another app may use too, so
// it registers the layout, and the cluster gives the layout a type number of
// its own, from 0x80000000 up.  The client sends each order under that number
// and hands the app each record under 2004 again.  The example also declares an
// index over the user field, as <schemaid>/user.
//
//   tsx examples/appmsg.ts --gw host:port [--stream path] [--token t]
//
// It creates the stream when it is missing, stores and registers the layout,
// declares the index, publishes three orders, reads them back, prints each
// order's user, qty and symbol, and exits.  The index is declared on a stream
// that holds no record yet, so run it against a fresh stream.

import { parseArgs } from 'node:util';
import * as x2 from '../../gen/x2_gen';
import * as ams from '../../gen/ams_gen';
import { FieldkindEnum } from '../../gen/lib_x2cli_gen';
import { Admin } from '../../lib_x2cli/admin';
import { Client, MessagesOf, type ClientEvent } from '../../lib_x2cli/client';
import { LayoutStore } from '../../lib_x2cli/layout';
import { SchemaIdText } from '../../lib_x2cli/lib_x2prot';
import { Schema } from '../../lib_x2cli/schema';

// The frame of one order.
function Order(qty: number, price: bigint, symbol: string, user: number, ioc = false): Uint8Array {
  const msg = new ams.SampMengNewOrderReqMsg(ioc, qty, new ams.I64Price8(price), new ams.SampMengSymbol(symbol), user);
  const buf = new Uint8Array(ams.SampMengNewOrderReqMsg.size());
  ams.SampMengNewOrderReqMsg_Encode(new DataView(buf.buffer), 0, msg);
  return buf;
}

const orders = [Order(100, 1250000000n, 'ACME', 7), Order(-40, 1275000000n, 'ACME', 9), Order(5, 10125000000n, 'INIT', 7, true)];

// The example's state.  The layout store and the schema loader take their
// events first, and hand on the rest.
class App {
  admin: Admin;
  layout = new LayoutStore(ams.SampMengNewOrderReqMsg_Openacr);
  schema = new Schema();
  created = false;
  indexed = false;
  open: bigint | null = null;
  fetch: bigint | null = null;
  sid: bigint | null = null;
  eof = 0n;

  constructor(
    public client: Client,
    public stream: string,
  ) {
    this.admin = new Admin(client);
  }

  // Take one event of the client.
  event(ev: ClientEvent) {
    for (const e1 of this.layout.handle(this.client, ev)) {
      for (const e2 of this.schema.handle(this.client, e1)) {
        this.take(e2);
      }
    }
  }

  // Act on one event.
  take(ev: ClientEvent) {
    const c = this.client;
    if (ev.kind === 'authok' && !this.created) {
      this.created = true;
      this.admin.createStream(this.stream).then(
        () => {
          const rid = c.open(this.stream, { mode: 'append' });
          this.open = typeof rid === 'bigint' ? rid : null;
        },
        (err) => this.fail(`the stream was not created: ${err.message}`),
      );
    } else if (ev.kind === 'appmsg') {
      if (ev.clusterType === 0) {
        this.fail(`the cluster gave the layout no type number: ${ev.error}`);
        return;
      }
      const schema = SchemaIdText(ev.sid);
      console.log(`layout ${schema} type ${ev.localType} is cluster type ${ev.clusterType}`);
      // a keyed index is declared on a stream that holds no record yet, so the
      // orders wait for the declaration to end
      this.admin.createIndex(`${this.stream}:byuser`, `${schema}/user`).then(
        () => {
          this.indexed = true;
          this.publish();
        },
        (err) => this.fail(`the index was not declared: ${err.message}`),
      );
    } else if (ev.kind === 'opened' && ev.rid === this.open && ev.write && this.sid === null) {
      this.sid = ev.sid;
      this.eof = ev.eof;
      this.publish();
    } else if (ev.kind === 'syncend' && ev.why === x2.UASyncEndMsg_why_Enum.answered && this.fetch === null) {
      const flags = new x2.FetchFlags();
      flags.acklevel = 1;
      const rid = c.read(ev.sid, this.eof, this.eof + BigInt(orders.length), flags);
      this.fetch = typeof rid === 'bigint' ? rid : null;
    } else if (ev.kind === 'records' && this.sid !== null) {
      for (const m of MessagesOf(ev, this.sid)) {
        const user = this.schema.field(c, m.payload, 'user', FieldkindEnum.int_);
        const qty = this.schema.field(c, m.payload, 'qty', FieldkindEnum.int_);
        const sym = this.schema.field(c, m.payload, 'symbol', FieldkindEnum.string);
        // the record reaches the app under its own number, and the cluster
        // keeps it under the layout's
        const typ = new DataView(m.payload.buffer, m.payload.byteOffset).getUint32(0, true);
        console.log(`order type ${typ} cluster type ${c.appmsgClusterType(m.payload)} user ${user.i} qty ${qty.i} symbol ${sym.str}`);
      }
    } else if (ev.kind === 'fetchend') {
      c.leave();
    } else if (ev.kind === 'gwerror') {
      this.fail(`the gateway refused: ${ev.text}`);
    } else if (ev.kind === 'ended' && ev.reason === x2.ReasonEnum.Success) {
      process.exit(0);
    } else if (ev.kind === 'ended') {
      this.fail(`the client ended, reason ${ev.reason}`);
    }
  }

  // Publish the orders once the stream is open and the index is declared, and
  // sync.  Each order goes out under its own type number, 2004, and the client
  // sends it under the cluster's.
  publish() {
    if (this.sid === null || !this.indexed) {
      return;
    }
    const r = this.client.publish(this.sid, this.eof, orders);
    if (r) {
      this.fail(`the publish was refused, why ${r.why}`);
      return;
    }
    this.client.sync(this.sid);
  }

  // End the program with the error TEXT.
  fail(text: string) {
    console.error(`appmsg: ${text}`);
    process.exit(1);
  }
}

function main() {
  const { values } = parseArgs({
    options: {
      gw: { type: 'string', default: '' },
      stream: { type: 'string', default: '/public/orders' },
      token: { type: 'string' },
    },
  });
  const gw = values.gw.includes('://') ? values.gw : 'tcp://' + values.gw;
  const client = new Client({ gw, token: values.token, hb: true });
  const app = new App(client, values.stream);
  client.on((ev) => app.event(ev));
  client.start();
}

main();
