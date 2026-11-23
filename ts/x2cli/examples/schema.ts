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
// Source: ts/x2cli/examples/schema.ts
//

// schema gives a stream's records a schema.  It registers an Avro schema on
// /sys/schema, publishes fills encoded by it on a stream, and reads the stream
// back, decoding each record into a Fill.  It leaves once every fill it
// published came back.
//
//   pnpm exec tsx examples/schema.ts --gw host:port --token t [--stream path]
//
// Writing /sys/schema takes a grant that root holds,
// so --token is root's token; for a local X2,
// x2cfg -token -user:root prints it.
//
// An Avro record carries its values and no field names.  Each record names its
// schema by an id instead: 16 bytes of the SHA-256 of the schema's kind, name and
// text.  The cluster keeps every schema on /sys/schema under its id, and a
// reader looks the id up to decode a record.  A producer therefore publishes a
// record only once the schema it names is committed, and the program goes
// through four steps, each started by the event that ends the one before:
//
//  0. create the stream of fills, which leaves a stream that exists as it is;
//  1. open /sys/schema, publish the schema keyed by its id, and read the
//     stream at the cluster's acklevel, which delivers only committed records;
//  2. once the schema comes back on that read, open the stream of fills, read
//     it from the start, and publish the fills;
//  3. print each record the read delivers, and leave once every fill came back.
//
// The program takes the id from the client's lib_x2prot and encodes the Avro
// itself, since the client decodes no Avro.  Registering the same text again
// gives the same id and changes nothing.
import { parseArgs } from 'node:util';
import * as x2 from '../../gen/x2_gen';
import { Uuid } from '../../gen/algo_gen';
import { Admin, AdminLostError } from '../../lib_x2cli/admin';
import { Client, MessagesOf, TAIL, type ClientEvent, type Refusal } from '../../lib_x2cli/client';
import { GetSchemaId, SchemaIdText } from '../../lib_x2cli/lib_x2prot';

// The schema of a Fill, in the compact JSON that x2write registers, so both
// register the same text under the same id.
const fillSchema = '{"type":"record","name":"Fill","fields":[{"name":"symbol","type":"string"},{"name":"qty","type":"int"},{"name":"price","type":"double"}]}';

// One trade, the value of a record of fillSchema.
interface Fill {
  symbol: string;
  qty: number;
  price: number;
}

// The records the program publishes.
const fills: Fill[] = [
  { symbol: 'ACME', qty: 100, price: 12.5 },
  { symbol: 'ACME', qty: 40, price: 12.75 },
  { symbol: 'INIT', qty: 7, price: 101.25 },
];

// The state of the program.
class Writer {
  client: Client;
  admin: Admin; // creates the stream of fills
  stream: string;
  id: Uint8Array; // the id of fillSchema
  schemaRec: Uint8Array; // the record that registers fillSchema
  acklevel = 0; // the acklevel the cluster promises, from authok
  creating = false; // the create of the stream of fills was sent and has not settled
  openSchema = -1n; // the open of /sys/schema, in lane mode
  schemaSid = -1n; // /sys/schema's stream id, from its first answer
  fetchSchema = -1n; // the read of /sys/schema at the acklevel
  committed = false; // the schema came back committed; the fills may go out
  openStream = -1n; // the open of the stream of fills
  sid = -1n; // the stream's id, from its first answer
  fetch = -1n; // the read of the stream, from position 0 on
  history = 0n; // the stream's eof at the first answer: a record below it is history
  next = 0n; // the seqno the next fill takes
  unsent: Uint8Array[] = []; // fills encoded and not yet published
  pending: Uint8Array[] = []; // fills published that have not come back, oldest first

  constructor(client: Client, stream: string) {
    this.client = client;
    this.admin = new Admin(client);
    this.stream = stream;
    this.id = SchemaId(fillSchema);
    this.schemaRec = SchemaRecord(this.id, fillSchema);
  }

  // Take one event of the Client.
  event(ev: ClientEvent) {
    if (ev.kind === 'authok') {
      this.acklevel = ev.acklevel;
      if (this.openSchema < 0n && !this.creating) {
        this.creating = true;
        this.admin.createStream(this.stream).then(
          () => this.streamCreated(),
          (err) => this.createFailed(err),
        );
      }
    } else if (ev.kind === 'opened' && ev.rid === this.openSchema) {
      this.schemaOpened(ev);
    } else if (ev.kind === 'opened' && ev.rid === this.openStream) {
      this.streamOpened(ev);
    } else if (ev.kind === 'records' && ev.rid === this.fetchSchema) {
      for (const msg of MessagesOf(ev, this.schemaSid)) {
        this.schemaCommitMaybe(msg.payload);
      }
    } else if (ev.kind === 'records' && ev.rid === this.fetch) {
      this.fills(ev);
    } else if (ev.kind === 'pubroom') {
      this.publish();
    } else if (ev.kind === 'gwerror') {
      this.fail(`the gateway refused: ${ev.text}`);
    } else if (ev.kind === 'writeend') {
      this.fail(`the gateway took a write role: ${ev.text}`);
    } else if (ev.kind === 'fetchend') {
      this.fail(`the read ended: ${ev.text}`);
    } else if (ev.kind === 'ended' && ev.reason === x2.ReasonEnum.Success) {
      process.exit(0);
    } else if (ev.kind === 'ended') {
      this.fail(`the client ended, reason ${ev.reason}`);
    }
  }

  // The stream of fills exists: open /sys/schema, which the client opens again
  // after a lost connection.
  streamCreated() {
    this.creating = false;
    this.openSchema = this.must(this.client.open('/sys/schema', { mode: 'lane' }));
  }

  // The create of the stream of fills failed.  A create lost with the
  // connection is sent again on the next "authok"; any other error ends the
  // program.
  createFailed(err: Error) {
    this.creating = false;
    if (!(err instanceof AdminLostError)) {
      this.fail(`the stream was not created: ${err.message}`);
    }
  }

  // /sys/schema opened.  The first answer reads the stream from its eof at the
  // cluster's acklevel, so the read delivers a record only once the cluster
  // holds it committed.  Until the schema comes back, every answer publishes it
  // at the eof, again after a lost connection: a second copy is the same bytes
  // under the same key, so it changes nothing.
  schemaOpened(ev: Extract<ClientEvent, { kind: 'opened' }>) {
    if (this.schemaSid < 0n) {
      this.schemaSid = ev.sid;
      const flags = new x2.FetchFlags();
      flags.acklevel = this.acklevel;
      this.fetchSchema = this.must(this.client.read(this.schemaSid, ev.eof, TAIL, flags));
    }
    if (!this.committed) {
      this.client.publish(this.schemaSid, ev.eof, this.schemaRec);
    }
  }

  // Take a record DATA of the read of /sys/schema.  The first record equal to
  // the program's own schema record says the schema is committed, and the
  // program opens the stream of fills.
  schemaCommitMaybe(data: Uint8Array) {
    if (!this.committed && SameBytes(data, this.schemaRec)) {
      this.committed = true;
      console.log('committed');
      this.openStream = this.must(this.client.open(this.stream, { mode: 'lane' }));
    }
  }

  // The stream of fills opened.  The first answer reads the stream from the
  // start and follows its tail, and encodes the fills.  Every answer publishes
  // what waits, from the eof: a fill sent before a lost connection may not have
  // landed, so it goes again.
  streamOpened(ev: Extract<ClientEvent, { kind: 'opened' }>) {
    if (this.sid < 0n) {
      this.sid = ev.sid;
      this.history = ev.eof;
      this.fetch = this.must(this.client.read(ev.sid, 0n, TAIL));
      this.unsent = fills.map((f) => AvroRecord(this.id, EncodeFill(f)));
    }
    this.next = ev.eof;
    this.unsent = [...this.pending, ...this.unsent];
    this.pending = [];
    this.publish();
  }

  // Print each message of a record of the stream, and leave once every fill the
  // program published came back.  A message past history equal to the oldest
  // pending fill is the program's own coming back.
  fills(ev: Extract<ClientEvent, { kind: 'records' }>) {
    for (const msg of MessagesOf(ev, this.sid)) {
      this.print(msg.payload);
      if (msg.pos >= this.history && this.pending.length > 0 && SameBytes(this.pending[0], msg.payload)) {
        this.pending.shift();
      }
    }
    if (this.sid >= 0n && this.unsent.length === 0 && this.pending.length === 0) {
      this.client.leave();
    }
  }

  // Publish the fills that wait at the next seqnos.  A refusal leaves them to
  // wait for pubroom or the stream's next answer.
  publish() {
    if (this.sid >= 0n && this.unsent.length > 0) {
      if (this.client.publish(this.sid, this.next, this.unsent) === undefined) {
        this.next += BigInt(this.unsent.length);
        this.pending.push(...this.unsent);
        this.unsent = [];
      }
    }
  }

  // Print one record DATA of the stream: a Fill when it is an Avro record of
  // fillSchema, and its length otherwise.
  print(data: Uint8Array) {
    const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
    const avro = data.length >= 24 && view.getUint32(0, true) === x2.x2_Msgtype.AvroMsg ? x2.AvroMsg_Decode(view, 0) : null;
    if (avro === null) {
      console.log(`other len:${data.length}`);
    } else if (!SameBytes(avro.schema.value.value, this.id)) {
      console.log(`other schema:${UuidText(avro.schema.value.value)}`);
    } else {
      const f = DecodeFill(avro.data);
      console.log(f === null ? 'bad fill' : `fill symbol:${f.symbol} qty:${f.qty} price:${f.price}`);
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
    console.error(`schema: ${why}`);
    process.exit(1);
  }
}

// The id of the Avro schema TEXT, which lib_x2prot's GetSchemaId computes: the
// first 16 bytes of the SHA-256 of the kind's byte, the name, one zero byte and
// the text.  An Avro schema has an empty name.
function SchemaId(text: string): Uint8Array {
  return GetSchemaId(x2.SchemakindEnum.avsc, '', text);
}

// ID as /sys/schema keys it.
function UuidText(id: Uint8Array): string {
  return SchemaIdText(id);
}

// The record that registers schema TEXT under ID: a KeyedMsg keyed by the id's
// text, holding the SchemaMsg.
function SchemaRecord(id: Uint8Array, text: string): Uint8Array {
  const bytes = new TextEncoder().encode(text);
  const schema = Frame(x2.SchemaMsg_Encode, new x2.SchemaMsg(new x2.Schemakind(x2.SchemakindEnum.avsc), '', bytes), 64 + bytes.length);
  return Frame(x2.KeyedMsg_Encode, new x2.KeyedMsg(undefined, undefined, UuidText(id), schema), 64 + schema.length);
}

// The record that carries the Avro body BODY of schema ID: an x2.AvroMsg.
function AvroRecord(id: Uint8Array, body: Uint8Array): Uint8Array {
  return Frame(x2.AvroMsg_Encode, new x2.AvroMsg(new x2.SchemaId(new Uuid(id)), body), 24 + body.length);
}

// The Avro binary encoding of F, field by field in the schema's order: a
// string is its length and its bytes, an int a zigzag varint, and a double 8
// bytes little-endian.
function EncodeFill(f: Fill): Uint8Array {
  const symbol = new TextEncoder().encode(f.symbol);
  const price = new Uint8Array(8);
  new DataView(price.buffer).setFloat64(0, f.price, true);
  return Uint8Array.from([...Varint(symbol.length), ...symbol, ...Varint(f.qty), ...price]);
}

// The Fill that the Avro body BODY encodes, or null when it does not decode.
function DecodeFill(body: Uint8Array): Fill | null {
  const len = ReadVarint(body, 0);
  const qty = len && ReadVarint(body, len.next + len.value);
  let ret: Fill | null = null;
  if (len && qty && body.length - qty.next === 8) {
    const symbol = new TextDecoder().decode(body.subarray(len.next, len.next + len.value));
    const price = new DataView(body.buffer, body.byteOffset + qty.next, 8).getFloat64(0, true);
    ret = { symbol, qty: qty.value, price };
  }
  return ret;
}

// The zigzag varint of the int N, Avro's encoding of an int or a long.
function Varint(n: number): number[] {
  let u = n >= 0 ? n * 2 : -n * 2 - 1;
  const ret: number[] = [];
  while (u >= 0x80) {
    ret.push((u % 0x80) | 0x80);
    u = Math.floor(u / 0x80);
  }
  ret.push(u);
  return ret;
}

// The zigzag varint at OFF of BUF, and the offset past it, or null when it
// runs past the end.
function ReadVarint(buf: Uint8Array, off: number): { value: number; next: number } | null {
  let u = 0;
  let scale = 1;
  let ret: { value: number; next: number } | null = null;
  for (let i = off; i < buf.length && ret === null; i++) {
    u += (buf[i] & 0x7f) * scale;
    scale *= 0x80;
    if ((buf[i] & 0x80) === 0) {
      ret = { value: u % 2 === 0 ? u / 2 : -(u + 1) / 2, next: i + 1 };
    }
  }
  return ret;
}

// The frame that ENC writes for MSG, in a buffer of CAP bytes.
function Frame<T>(enc: (view: DataView, offset: number, msg: T) => number, msg: T, cap: number): Uint8Array {
  const buf = new Uint8Array(cap);
  const n = enc(new DataView(buf.buffer), 0, msg);
  return buf.slice(0, n);
}

// Whether A and B hold the same bytes.
function SameBytes(a: Uint8Array, b: Uint8Array): boolean {
  return a.length === b.length && a.every((v, i) => v === b[i]);
}

function main() {
  const { values } = parseArgs({
    options: {
      gw: { type: 'string', default: '' },
      stream: { type: 'string', default: '/public/fills' },
      token: { type: 'string' },
    },
  });
  const gw = values.gw.includes('://') ? values.gw : 'tcp://' + values.gw;
  const client = new Client({ gw, token: values.token, hb: true });
  const writer = new Writer(client, values.stream);
  console.log(`schema ${UuidText(writer.id)}`);
  client.on((ev) => writer.event(ev));
  client.start();
}

main();
