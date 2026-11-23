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
// Source: ts/x2cli/tsx2write.ts
//

// The line above runs this file with its package's own tsx from wherever it is
// called, so a test starts it as one program, as it starts the C++ one.
// The TypeScript x2write: it takes the C++ x2write's command line and does what
// that x2write does with it, so a test may run either.  It publishes each line
// of its input as one record on a stream, skipping an empty line, and exits once
// the gateway has sequenced every record.  It carries the options below and
// refuses any other.
//
//   tsx2write.ts [-gw:<gateways>] [<stream>] [-mode:lane] [-payload:text] [-in_file:FILE]
//                [-max_batch_size:N] [-printacks:N] [-q] [-conn_max_retry:N]
//                [-conn_backoff:SEC] [-conn_timeout:SEC] [-token:TOKEN] [-user:USER] [-r] [-env:ENV]
//
// The stream defaults to /public/anon.  -max_batch_size is taken and ignored,
// because the Client batches its records in its write buffer.  -conn_max_retry,
// -conn_backoff and -conn_timeout set the retry budget, the least time between
// two dials of one gateway, and the time a dial has to answer, as they do for
// the C++ x2write.
//
// The writer publishes each record once, numbered from the eof of its first
// open, and keeps a record only until it is published.  After a lost
// connection the Client opens the stream again, and the reopen answers the eof
// the cluster holds.  An eof below the position past the last record published
// means that records published into the outage reached no sequencer, so the
// tool prints x2write.gap and exits 1.  Otherwise it prints
// x2write.resume_unverified, because a lane eof counts every writer of the
// stream and so may cover a lost record of this one, and it publishes on from
// the eof.  These are the C++ x2write's lane mode lines.  A record the gateway
// refuses, and a close of the stream by the gateway, end the tool with the C++
// x2write's line for it.  The tool prints the C++ x2write's connected,
// disconnected and connect_error lines, and -q silences the first two.
//
// The tool stops reading its input while pubcredit holds the writer or the
// records read and not yet published pass PENDING_MAX bytes, as the C++
// x2write's read step waits for room, and reads on once they are out.
//
// The tool runs on the JavaScript event loop beside the Client, as the C++
// x2write runs in lib_x2cli's step loop.  Its state is a few plain variables
// that only its handlers change: the input's handlers, and the Client's events,
// each handler standing for the C++ x2write's handler that its comment names.
// Each one runs to completion before the loop takes the next input, so the
// tool judges a reopen when its "opened" arrives, before it publishes again.
import { createReadStream } from "node:fs";
import * as x2 from "../gen/x2_gen";
import { Client, RawRecord, type ClientEvent } from "../lib_x2cli/client";
import { ConnLog, Ended, Exit, Fail, Parse, ToolError, ToolOptions } from "./x2tool";
import { SsimVal } from "../lib_x2cli/index";

// The bytes of records read and not yet published past which the tool stops
// reading its input, the room the C++ x2write's read step asks of its
// connection (OutRoomQ).
const PENDING_MAX = 64 << 20;

function Main() {
  const cmd = Parse(process.argv.slice(2), ["gw", "stream", "mode", "payload", "in_file", "max_batch_size", "printacks", "q", "conn_max_retry", "conn_backoff", "conn_timeout", "token", "user", "r", "env"]);
  const streams = [...cmd.list("stream"), ...cmd.pos];
  if (streams.length > 1) {
    throw new ToolError(`one stream to write, got ${streams.length}`);
  }
  const stream = streams.length === 1 && streams[0] !== "" ? streams[0] : "/public/anon";
  if (cmd.str("mode", "lane") !== "lane") {
    throw new ToolError(`-mode:${cmd.str("mode", "")} is not supported`);
  }
  if (cmd.str("payload", "text") !== "text") {
    throw new ToolError(`-payload:${cmd.str("payload", "")} is not supported`);
  }
  // the C++ x2write prints acks unless told not to, and this one prints none
  const printacks = cmd.str("printacks", "Y");
  if (!["N", "false", "0"].includes(printacks)) {
    throw new ToolError(`-printacks:${printacks} is not supported; pass -printacks:N`);
  }
  const file = cmd.str("in_file", "-");
  const c = new Client(ToolOptions(cmd, "lb", "x2write"));
  const log = new ConnLog("x2write", cmd.bool("q"));
  const input = file === "-" ? process.stdin : createReadStream(file);
  // the records read and not yet published, in input order, and their bytes;
  // NEXT is the seqno the first of them takes, which is the position past the
  // last record published
  let pending: Uint8Array[] = [];
  let pendingBytes = 0;
  let open = -1n;
  let sid = -1n;
  let next = 0n;
  let roomWait = false;
  let inputEnd = false;
  let syncOut = false;
  // the tool's own end leaves the client, which makes the events after it moot
  let done = false;
  // End the tool with exit code CODE (C++ ExitMaybe).
  const finish = (code: number) => {
    done = true;
    log.leave(c);
    Exit(code);
  };
  // Publish every record read, unless pubcredit holds the writer, and ask where
  // the stream ends once the input has ended and every record is out (C++
  // cd_fdin_read_Step, PubMsg and SendSync).  The input is read while the
  // writer has room for it.
  const fdinReadStep = () => {
    const Why = x2.Refusal_why_Enum;
    if (!done && sid >= 0n && !roomWait && pending.length > 0) {
      const r = c.publish(sid, next, pending);
      if (r === undefined) {
        next += BigInt(pending.length);
        pending = [];
        pendingBytes = 0;
      } else if (r.why === Why.no_room) {
        // the records ahead of seqno r.seq went out
        const sent = pending.slice(0, Number(r.seq - next));
        pending = pending.slice(sent.length);
        pendingBytes -= sent.reduce((n, rec) => n + rec.length, 0);
        next = r.seq;
        roomWait = true;
      } else if (r.why === Why.not_open || r.why === Why.past_next) {
        // the connection dropped, or a reopen answered an eof below NEXT,
        // before the writer heard; the reopen's answer (opened) decides
      } else {
        Fail("x2write", null, `the client refused the publish, why ${Why[r.why] ?? r.why}`);
      }
    }
    if (!done && sid >= 0n && inputEnd && pending.length === 0 && !syncOut) {
      const r = c.sync(sid);
      if (r !== undefined && r.why !== Why.in_use) {
        Fail("x2write", null, `the client refused the sync, why ${Why[r.why] ?? r.why}`);
      }
      syncOut = true;
    }
    if (roomWait || pendingBytes > PENDING_MAX) {
      input.pause();
    } else if (!inputEnd) {
      input.resume();
    }
  };
  // The login (C++ AuthOkCb and SendOpenStream): open the stream in lane mode,
  // once, since the x2cli library opens it again after a lost connection.
  const onAuthOk = () => {
    if (open < 0n) {
      const r = c.open(stream, { mode: "lane" });
      if (typeof r !== "bigint") {
        Fail("x2write", null, `the client refused the open, why ${x2.Refusal_why_Enum[r.why] ?? r.why}`);
      } else {
        open = r;
      }
    }
  };
  // The open's answer (C++ In_GUOpenStreamResponseMsg).  The first one numbers
  // the records from its eof.  The answer of a reopen judges the outage: an eof
  // below NEXT means the cluster holds less than the tool published, and the
  // input has moved past the records it lost, so the tool prints x2write.gap
  // and ends.  Otherwise it publishes on from the eof, which counts every
  // writer of the lane, so it says the resume is unverified.
  const onOpened = (ev: Extract<ClientEvent, { kind: "opened" }>) => {
    if (ev.rid !== open) {
      // another open's answer
    } else if (sid >= 0n && ev.eof < next) {
      process.stderr.write(
        `x2write.gap  name:${SsimVal(ev.name)}  held:${ev.eof}  sent:${next}  nrecord:${next - ev.eof}  comment:${SsimVal("records published into the outage reached no sequencer")}\n`,
      );
      finish(1);
    } else {
      if (sid >= 0n) {
        process.stderr.write(
          `x2write.resume_unverified  name:${SsimVal(ev.name)}  held:${ev.eof}  sent:${next}  comment:${SsimVal("a lane eof counts every writer, so this resume cannot confirm the stream is whole")}\n`,
        );
      }
      sid = ev.sid;
      next = ev.eof;
      roomWait = false;
      syncOut = false;
      fdinReadStep();
    }
  };
  // The end of a sync (C++ In_GUSyncMsg): the tool is done once the input has
  // ended and the eof covers every record it published.  The gateway's refusal
  // of the sync ends the tool with its line.  A sync that the end of the write
  // role or of the client ended leaves the end to that event, writeend or
  // ended.
  const onSyncEnd = (ev: Extract<ClientEvent, { kind: "syncend" }>) => {
    if (ev.sid !== sid) {
      // another stream's sync
    } else if (ev.why === x2.UASyncEndMsg_why_Enum.answered) {
      syncOut = false;
      if (inputEnd && pending.length === 0 && ev.eof >= next) {
        finish(0);
      } else {
        fdinReadStep();
      }
    } else if (ev.why === x2.UASyncEndMsg_why_Enum.refused) {
      Fail("x2write", ev, ev.text);
    } else {
      syncOut = false;
    }
  };
  c.on((ev) => {
    log.event(ev);
    if (done) {
      // the tool has ended
    } else if (ev.kind === "authok") {
      onAuthOk();
    } else if (ev.kind === "opened") {
      onOpened(ev);
    } else if (ev.kind === "pubroom" && ev.sid === sid) {
      // the room that pubcredit held the writer for (C++ lib_x2cli's PubRoomQ)
      roomWait = false;
      fdinReadStep();
    } else if (ev.kind === "syncend") {
      onSyncEnd(ev);
    } else if (ev.kind === "rejected" && ev.sid === sid) {
      // a refused record (C++ In_GUAckMsg)
      Fail("x2write", ev, `publish seq ${ev.beg} rejected, reason ${ev.reason}`);
    } else if (ev.kind === "writeend" && ev.rid === open) {
      // the gateway closed the stream, or refused the write reopen (C++
      // In_GUCloseStreamMsg, and MsgCb of a GUErrorMsg)
      Fail("x2write", ev, ev.text);
    } else if (ev.kind === "closed" && ev.sid === sid && ev.reason !== x2.ClosereasonEnum.userreq) {
      Fail("x2write", ev, `stream closed by the gateway, reason ${ev.reason}`);
    } else if (ev.kind === "gwerror" && (ev.rid === open || ev.sid === sid)) {
      Fail("x2write", ev, ev.text);
    } else if (ev.kind === "openend" && ev.rid === open && sid < 0n) {
      // the open selected no stream (C++ In_GUEndRequestMsg)
      Fail("x2write", null, `no stream matches ${stream}`);
    } else if (ev.kind === "ended") {
      Ended("x2write", ev);
    }
  });
  // The input (C++ cd_fdin_read_Step and cd_fdin_eof_Step).  A line ends at a
  // newline, which goes, and keeps every other byte, a carriage return
  // included, as the C++ x2write frames a text record; an empty line is
  // skipped, and the last line needs no newline.
  let rest = Buffer.alloc(0);
  const take = (line: Buffer) => {
    if (line.length > 0) {
      const rec = RawRecord(line);
      pending.push(rec);
      pendingBytes += rec.length;
    }
  };
  input.on("data", (chunk: Buffer) => {
    let buf = Buffer.concat([rest, chunk]);
    for (let nl = buf.indexOf(10); nl >= 0; nl = buf.indexOf(10)) {
      take(buf.subarray(0, nl));
      buf = buf.subarray(nl + 1);
    }
    rest = buf;
    fdinReadStep();
  });
  // an input that does not open or fails to read ends the tool with its line
  input.on("error", (e: Error) => {
    Fail("x2write", null, `${file}: ${e.message}`);
  });
  input.on("end", () => {
    take(rest);
    inputEnd = true;
    fdinReadStep();
  });
  c.start();
}

try {
  Main();
} catch (e) {
  Fail("x2write", null, (e as Error).message);
}
