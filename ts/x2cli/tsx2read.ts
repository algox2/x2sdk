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
// Source: ts/x2cli/tsx2read.ts
//

// The line above runs this file with its package's own tsx from wherever it is
// called, so a test starts it as one program, as it starts the C++ one.
// The TypeScript x2read: it takes the C++ x2read's command line and does what
// that x2read does with it, so a test may run either.  It reads one or more
// streams, each over a range of its own, and prints one line per message: the
// data of an x2.RawMsg, and the raw bytes of any other payload.  It carries the
// options below and refuses any other.
//
//   tsx2read.ts [-gw:<gateways>] <stream>[@<range>]... [-format:human|none] [-report] [-progress:SEC] [-q]
//               [-conn_max_retry:N] [-conn_backoff:SEC] [-conn_timeout:SEC] [-token:TOKEN] [-user:USER] [-r] [-env:ENV]
//               [-schema:none|lazy] [-field:PATH] [-watch:0]
//
// Each stream address splits with SplitKeyAddr (lib_x2cli/lib_x2prot.ts), as
// the C++ x2read splits it.  The tool refuses an address that does not split,
// and one with a key part, since it reads positions alone.  A range takes every
// form of a position range that the x2read README defines, eof-relative ones
// included, and a stream named without a range reads as `..`.  Each range
// resolves against the eof that its own open answers, and a left endpoint left
// out starts where the open says a reader starts.  The lines of several streams
// interleave as their records arrive, and no line names its stream, as in the
// C++ x2read.  The run ends once every read has reached the end of its range,
// so a read that follows the tail keeps it going.  -format:none prints no
// message and turns on -q, as in the C++ x2read.
// -field prints the field at PATH of each message in place of the message, as a
// lib_x2cli.Fieldval row.  -schema:lazy loads the layout of each app message the
// read meets from /sys/schema, and holds its record back until the layout
// arrives, so a field of an app message reads by its layout (lib_x2cli's
// Schema).  A field of a JSON or Avro body reads as unparsed.
// -conn_max_retry, -conn_backoff and -conn_timeout set the retry budget, the
// least time between two dials of one gateway, and the time a dial has to
// answer, as they do for the C++ x2read.  The tool prints the C++ x2read's
// connected, disconnected and connect_error lines, and -q silences the first
// two.  A -gw named as a ws:// URL reads over the gateway's WebSocket.
//
// The tool prints the C++ x2read's report.x2read line with the same fields in
// the same order.  It counts the messages read (tot_msgs) and their bytes,
// headers included (tot_bytes), over every stream, and its stream field joins
// the streams as the command line names them with commas.  -progress prints the
// line as the tool starts and every SEC seconds after, with the rates since the
// last line.  -report or -progress prints it once more when the run ends,
// however it ends, with the rates over the whole run.  SIGTERM and SIGUSR1 end
// the run, as they end the C++ x2read, so a caller that bounds a read with
// timeout reads its count from that line.
//
// The tool runs on the JavaScript event loop beside the Client, as the C++
// x2read runs in lib_x2cli's step loop.  An interval timer of that loop prints
// each progress report, and a signal reaches the tool as an event of that loop.
// Its state is a few plain variables that only its handlers change, and each
// handler stands for the C++ x2read's handler that its comment names.
import * as x2 from "../gen/x2_gen";
import { Client, MessagesOf, type ClientEvent } from "../lib_x2cli/client";
import { requestIdGen, SsimVal } from "../lib_x2cli/index";
import { FieldvalText, Schema } from "../lib_x2cli/schema";
import { SplitKeyAddr } from "../lib_x2cli/lib_x2prot";
import { AddrText, ConnLog, DoubleText, Ended, Exit, Fail, Parse, ProcIdText, ReadRange, ToolError, ToolOptions, UnTime } from "./x2tool";

const NEWLINE = new Uint8Array([10]);

// The line that x2read prints for message payload PAYLOAD, as bytes: the data
// of an x2.RawMsg as it came, and any other payload whole.
function LineOf(payload: Uint8Array): Uint8Array {
  const view = new DataView(payload.buffer, payload.byteOffset, payload.byteLength);
  const raw = payload.length >= 8 && view.getUint32(0, true) === x2.x2_Msgtype.RawMsg;
  return raw ? payload.subarray(8, Math.min(payload.length, view.getUint32(4, true))) : payload;
}

function Main() {
  const cmd = Parse(process.argv.slice(2), ["gw", "stream", "format", "report", "progress", "q", "conn_max_retry", "conn_backoff", "conn_timeout", "token", "schema", "field", "watch", "user", "r", "env"]);
  // amc writes an enum option even at its default, so these come with every
  // command line a test builds; only their defaults are carried out
  const schemaload = cmd.str("schema", "none");
  if (schemaload !== "none" && schemaload !== "lazy") {
    throw new ToolError(`-schema:${schemaload} is not supported`);
  }
  const field = cmd.str("field", "");
  const schema = new Schema();
  if (!["", "0"].includes(cmd.str("watch", ""))) {
    throw new ToolError(`-watch:${cmd.str("watch", "")} is not supported`);
  }
  const streams = [...cmd.list("stream"), ...cmd.pos];
  if (streams.length === 0) {
    throw new ToolError("no stream to read");
  }
  const format = cmd.str("format", "human");
  if (format !== "human" && format !== "none") {
    throw new ToolError(`-format:${format} is not supported`);
  }
  const report = cmd.bool("report");
  const progress = cmd.num("progress", 0);
  if (progress < 0) {
    throw new ToolError(`-progress:${progress} is below 0`);
  }
  // One stream the command line names: its text, range included, the stream,
  // the text of its range, null when it names none, and its open's request id
  // once the open went out.  OPENED says an answer came, and ENDED that the
  // open ended.
  const specs = streams.map((text) => {
    const addr = SplitKeyAddr(text);
    if (!addr.ok) {
      throw new ToolError(`bad key address ${text}`);
    }
    if (addr.keyspec.keyed) {
      throw new ToolError(`key address ${text}: read it with the C++ x2read`);
    }
    const range = addr.range === "" ? null : addr.range;
    if (ReadRange(range, 0n, 0n) === null) {
      throw new ToolError(`bad range ${range}`);
    }
    return { text, name: addr.name, range, open: -1n, opened: false, ended: false };
  });
  type Spec = (typeof specs)[number];
  // The read of one stream that an open answered, as the C++ x2read keeps it in
  // an FFetch: the stream as the command line names it, its id, the range
  // resolved against the answer, and its fetch's request id once the fetch went
  // out.  DONE says the range is read.
  interface Fetch {
    name: string;
    sid: bigint;
    beg: bigint;
    end: bigint;
    rid: bigint;
    done: boolean;
  }
  const fetches: Fetch[] = [];
  const opts = ToolOptions(cmd, "random", "x2read");
  const c = new Client(opts);
  // the C++ x2read prints no text beside output that is not text
  const log = new ConnLog("x2read", cmd.bool("q") || format === "none");
  // the read's state, which only the handlers below change
  let asked = false;
  let nmsg = 0;
  let nbyte = 0;
  // the tool's own leave ends the client, which makes the events after it moot
  let done = false;
  // The report's names of the read: the proc id of the Client's request ids,
  // and the gateways it dials, as the C++ x2read names the ones it resolved.
  // When the run started, in ms of performance.now(), and what the last report
  // counted.
  const id = ProcIdText(requestIdGen.next_request_id.proc_id);
  const gw = ([] as string[]).concat(opts.gw).map(AddrText).join(",");
  const start = performance.now();
  let last = { at: start, nmsg: 0, nbyte: 0 };
  let timer: ReturnType<typeof setInterval> | undefined;
  // Print the report.x2read line, as the C++ x2read's ProgressReport prints
  // it: the messages read and their bytes, their rates since the last report,
  // the seconds since the run started, the time, the logins, and the
  // connections lost.
  const progressReport = () => {
    const now = performance.now();
    const dt = Math.max(1e-10, (now - last.at) / 1000);
    const f = (key: string, value: string | number) => `  ${key}:${SsimVal(String(value))}`;
    process.stdout.write(
      "report.x2read" +
        f("id", id) +
        f("stream", streams.join(",")) +
        f("gw", gw) +
        f("msg_sec", DoubleText((nmsg - last.nmsg) / dt)) +
        f("mb_sec", DoubleText((nbyte - last.nbyte) / dt / 1e6)) +
        f("tot_bytes", nbyte) +
        f("tot_msgs", nmsg) +
        f("elapsed", DoubleText((now - start) / 1000)) +
        f("time", UnTime(Date.now())) +
        f("n_connect", log.logins) +
        f("n_disconnect", log.drops) +
        "\n",
    );
    last = { at: now, nmsg, nbyte };
  };
  // End the run's reports: stop the timer, and under -report or -progress
  // print the report that ends the run, with the rates over the whole run, as
  // the C++ x2read prints it once its main loop ends.  Every end of the run
  // calls it before the tool exits.
  const endReports = () => {
    clearInterval(timer);
    if ((report || progress > 0) && !done) {
      last = { at: start, nmsg: 0, nbyte: 0 };
      progressReport();
    }
    done = true;
  };
  // End the run as the tool's own end: once every range is read, or at a
  // signal.
  const finish = () => {
    endReports();
    log.leave(c);
    Exit(0);
  };
  // End the read with the C++ x2read's line for the refusal EV, or the error
  // TEXT.
  const fail = (ev: ClientEvent | null, text: string) => {
    endReports();
    Fail("x2read", ev, text);
  };
  // The stream whose open has request id RID and has not ended, and the read
  // whose fetch has request id RID.
  const openOf = (rid: bigint) => specs.find((sp) => sp.open === rid && !sp.ended);
  const fetchOf = (rid: bigint) => fetches.find((fe) => fe.rid === rid);
  // Leave once every open has ended and every read is done (C++ AllDoneQ).
  const doneMaybe = () => {
    if (specs.every((sp) => sp.ended) && fetches.every((fe) => fe.done)) {
      finish();
    }
  };
  // The login (C++ AuthOkCb and SendOpenStream): open every stream for read,
  // one open per stream the command line names, once, since the x2cli library
  // opens each stream again after a lost connection.
  const onAuthOk = () => {
    asked = true;
    for (const sp of specs) {
      const r = c.open(sp.name, { mode: "read" });
      if (typeof r !== "bigint") {
        fail(null, `the client refused the request, why ${x2.Refusal_why_Enum[r.why] ?? r.why}`);
        return;
      }
      sp.open = r;
    }
  };
  // An answer to the open of SP (C++ In_GUOpenStreamResponseMsg and
  // OpenAnswer): its range resolves against the positions the answer reports,
  // and the stream it names gets a read.  A read that the stream already has,
  // of another stream on the command line or of the same open sent again after
  // a lost connection, takes the new end while its fetch has not gone out.
  const onOpened = (sp: Spec, ev: Extract<ClientEvent, { kind: "opened" }>) => {
    sp.opened = true;
    const [beg, end] = ReadRange(sp.range, ev.beg, ev.eof) as [bigint, bigint];
    const fe = fetches.find((g) => g.sid === ev.sid);
    if (fe === undefined) {
      fetches.push({ name: sp.name, sid: ev.sid, beg, end, rid: -1n, done: false });
    } else if (fe.rid < 0n) {
      fe.end = end;
    }
  };
  // The end of the open of SP (C++ In_GUEndRequestMsg and IssueHeldWork):
  // every read whose fetch has not gone out fetches its range, and a read whose
  // range is empty is done.  An open that selected no stream ends the run.
  const onOpenEnd = (sp: Spec) => {
    sp.ended = true;
    if (!sp.opened) {
      fail(null, `no stream matches ${sp.name}`);
      return;
    }
    const flags = new x2.FetchFlags();
    flags.acklevel = 1;
    for (const fe of fetches.filter((g) => g.rid < 0n && !g.done)) {
      const r = fe.beg >= fe.end ? undefined : c.read(fe.sid, fe.beg, fe.end, flags);
      if (r === undefined) {
        fe.done = true;
      } else if (typeof r !== "bigint") {
        fail(null, `the client refused the request, why ${x2.Refusal_why_Enum[r.why] ?? r.why}`);
        return;
      } else {
        fe.rid = r;
      }
    }
    doneMaybe();
  };
  // A record of the read FE (C++ In_Txnmsg): print each of its messages, a
  // line apiece, in one write.
  const onRecords = (fe: Fetch, ev: Extract<ClientEvent, { kind: "records" }>) => {
    const lines: Uint8Array[] = [];
    for (const m of MessagesOf(ev, fe.sid)) {
      nmsg++;
      nbyte += m.payload.length;
      if (format !== "none" && field !== "") {
        lines.push(Buffer.from(FieldvalText(schema.field(c, m.payload, field))), NEWLINE);
      } else if (format !== "none") {
        lines.push(LineOf(m.payload), NEWLINE);
      }
    }
    if (lines.length > 0) {
      process.stdout.write(Buffer.concat(lines));
    }
  };
  // The end of the fetch of the read FE (C++ In_GUEndRequestMsg): its range is
  // read, or it ended short.
  const onFetchEnd = (fe: Fetch, ev: Extract<ClientEvent, { kind: "fetchend" }>) => {
    if (ev.retcode === 0) {
      fe.done = true;
      doneMaybe();
    } else {
      fail(null, `the read of ${fe.name} ended early: ${ev.text}`);
    }
  };
  const handle = (ev: ClientEvent) => {
    log.event(ev);
    if (done) {
      // the tool has ended the read
    } else if (ev.kind === "authok" && !asked) {
      onAuthOk();
    } else if (ev.kind === "opened" && openOf(ev.rid) !== undefined) {
      onOpened(openOf(ev.rid)!, ev);
    } else if (ev.kind === "openend" && openOf(ev.rid) !== undefined) {
      onOpenEnd(openOf(ev.rid)!);
    } else if (ev.kind === "records" && fetchOf(ev.rid) !== undefined) {
      onRecords(fetchOf(ev.rid)!, ev);
    } else if (ev.kind === "fetchend" && fetchOf(ev.rid) !== undefined) {
      onFetchEnd(fetchOf(ev.rid)!, ev);
    } else if (ev.kind === "gwerror" && (specs.some((sp) => sp.open === ev.rid) || fetchOf(ev.rid) !== undefined)) {
      // the gateway refused an open or a fetch (C++ MsgCb of a GUErrorMsg)
      fail(ev, ev.text);
    } else if (ev.kind === "ended") {
      endReports();
      Ended("x2read", ev);
    }
  };
  // under -schema:lazy the loader takes each event first, and hands on the
  // events to act on, holding a record back until the layouts it needs arrive
  c.on((ev) => {
    for (const e of schemaload === "lazy" ? schema.handle(c, ev) : [ev]) {
      handle(e);
    }
  });
  // SIGTERM and SIGUSR1 end the run as its own end does, as the C++ x2read's
  // handler asks its main loop to end
  for (const signal of ["SIGTERM", "SIGUSR1"] as const) {
    process.on(signal, () => {
      if (!done) {
        finish();
      }
    });
  }
  // the first report prints as the tool starts, as the C++ x2read's recurring
  // timer first runs at once
  if (progress > 0) {
    progressReport();
    timer = setInterval(progressReport, progress * 1000);
  }
  c.start();
}

try {
  Main();
} catch (e) {
  Fail("x2read", null, (e as Error).message);
}
