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
// Target: rslib_x2cli (custom) -- The Rust client of X2: the x2cli library, its loop, its tools and its tests
// Source: rs/x2/src/bin/rsx2read/main.rs
//

//! rsx2read is the Rust x2read: it takes the C++ x2read's command line and does
//! what that x2read does with it, so a test may run either.  It reads one or
//! more streams, each over a range of its own, and prints one line per message:
//! the data of an x2.RawMsg, and the raw bytes of any other payload.  It carries
//! the options below and refuses any other.
//!
//! ```text
//! rsx2read [-gw:<gateways>] <stream>[@<range>]... [-format:human|none] [-report] [-progress:SEC] [-q]
//!          [-conn_max_retry:N] [-conn_backoff:SEC] [-conn_timeout:SEC] [-token:TOKEN] [-user:USER] [-r] [-env:ENV]
//!          [-schema:none|lazy] [-field:PATH] [-watch:0]
//! ```
//!
//! The tool splits each stream address with lib_x2prot::split_key_addr and
//! reads its range with lib_x2prot::msgrange_parse_str, as the C++ x2read does,
//! so a range takes every form of a position range that the x2read README
//! defines.  A bare stream name reads as `..`.  The tool refuses an address
//! with a key part, which the C++ x2read reads.  Each range resolves against
//! the eof that its own open answers (lib_x2prot::msgrange_resolve).  The
//! lines of several streams interleave as their records arrive, and no line
//! names its stream, as in the C++ x2read.  The run ends once every read has
//! reached the end of its range, so a read that follows the tail keeps it
//! going.  -format:none prints no message and turns on -q, as in the C++
//! x2read.  -field prints the field at PATH of each message in place of the
//! message, as a lib_x2cli.Fieldval row.  -schema:lazy loads the layout of each
//! app message the read meets from /sys/schema, and holds its record back
//! until the layout arrives, so a field of an app message reads by its layout
//! (x2::Schema).  A field of a JSON or Avro body reads as unparsed.  -conn_max_retry, -conn_backoff and -conn_timeout set the retry
//! budget, the backoff and the deadline of the dials, the first one included,
//! as they set lib_x2cli's for the C++ x2read.
//!
//! The tool prints the C++ x2read's report.x2read line with the same fields in
//! the same order.  It counts the messages read (tot_msgs) and their bytes,
//! headers included (tot_bytes), over every stream, and its stream field joins
//! the streams as the command line names them with commas.  The C++ x2read
//! counts each record's whole length, so its tot_bytes also holds the records'
//! own headers.  -progress prints the line as the loop starts and every SEC
//! seconds after, with the rates since the last line.  -report or -progress
//! prints it once more when the run ends, however it ends, with the rates over
//! the whole run.  SIGTERM and SIGUSR1 end the run, as they end the C++ x2read,
//! so a caller that bounds a read with timeout reads its count from that line.
//!
//! The tool runs on the loop, and each handler stands for a handler of the C++
//! x2read (cpp/x2read/x2read.cpp), whose name its comment gives.  It opens every
//! stream at the first login, fetches the ranges an open's answers resolved at
//! that open's end, and leaves once every range is read.  A read that loses its
//! connection carries on from the position consumed, which the x2cli library
//! keeps.  It prints the lines that lib_x2cli prints about the C++ x2read's
//! connection.

// the reader prints the gateway's errors, and leaves the writer's lines to
// x2write
#[allow(dead_code)]
#[path = "../x2tool/mod.rs"]
mod x2tool;

use std::io::{self, BufWriter, Write};
use std::process::ExitCode;
use std::time::{Instant, SystemTime};

use x2::{Client, Event, Handler, Input};
use x2gen::lib_x2cli::Fieldkind;
use x2gen::x2::{FetchFlags, Msgrange, Openmode, RequestId, Seqexpr, StreamId};

use x2tool::ConnLog;

/// The range of a stream named without one, as the C++ x2read reads a bare
/// name: from where the open says a reader starts, following the tail.
const FOLLOW_ALL: Msgrange = Msgrange {
    beg: Seqexpr {
        symbol: Seqexpr::symbol_open,
        base: 0,
        off: 0,
    },
    end: Seqexpr {
        symbol: Seqexpr::symbol_inf,
        base: 0,
        off: 0,
    },
    follow: true,
    single: false,
};

/// What one report counted: when it printed, and the messages read by then and
/// their bytes.  The next report's rates run from it.
struct Sample {
    at: Instant,
    nmsg: u64,
    nbyte: u64,
}

/// One stream the command line names: its text, range included, the stream,
/// the range, its open's request id once the open went out, whether an answer
/// came, and whether the open ended.
struct Spec {
    text: String,
    name: String,
    range: Msgrange,
    open: Option<RequestId>,
    opened: bool,
    ended: bool,
}

/// The read of one stream that an open answered, as the C++ x2read keeps it in
/// an FFetch: the stream as the command line names it, its id, the next
/// position the read prints and the end of its range, and its fetch's request
/// id once the fetch went out.  LIVE says the range reaches past the eof at the
/// open, so each message prints as it comes, and DONE that the range is read.
struct Fetch {
    name: String,
    sid: StreamId,
    next: u64,
    end: u64,
    live: bool,
    req: Option<RequestId>,
    done: bool,
}

/// The reader's state, as the C++ x2read keeps it in x2read::_db: the streams
/// to read, the reads their opens answered, and the counts the report prints.
struct Reader {
    /// The streams, in command line order, and the reads, in the order the
    /// opens answered them.
    specs: Vec<Spec>,
    fetches: Vec<Fetch>,
    /// The report's names of the read: the gateways the loop dials, and the
    /// proc id of the client's request ids.
    gw: String,
    id: String,
    /// When the run started, and what the last report counted.
    start_time: Instant,
    last: Sample,
    /// Print each message's data.
    human: bool,
    /// -field: the path printed in place of each message, or empty.
    field: String,
    /// The schema loader, which -schema:lazy runs on every event.
    schema: x2::Schema,
    lazy: bool,
    /// The opens went out.
    asked: bool,
    nmsg: u64,
    nbyte: u64,
    out: BufWriter<io::StdoutLock<'static>>,
    /// The run is over: every range was read, it failed, or a signal ended it.
    done: bool,
    /// The error that ended the read, printed as x2read.error, or an empty
    /// one when the read printed the line the C++ x2read prints.
    error: Option<String>,
    /// The lines about the connection.
    log: ConnLog,
}

impl Reader {
    /// Takes the proc id of the requests of the client C, which the report
    /// names, once.
    fn take_id(&mut self, c: &Client) {
        if self.id.is_empty() {
            self.id = x2tool::proc_id_text(c.proc_id());
        }
    }

    /// Returns the streams as the report names them: each as the command line
    /// names it, joined by commas.
    fn stream_text(&self) -> String {
        let texts: Vec<&str> = self.specs.iter().map(|s| s.text.as_str()).collect();
        texts.join(",")
    }

    /// Prints the report.x2read line and flushes stdout, as the C++ x2read's
    /// ProgressReport prints it: the messages read and their bytes, their rates
    /// since the last report, the seconds since the run started, the time, the
    /// logins, and the connections lost.  The line names the read as the C++
    /// line does: by the proc id of its requests, its streams as the command
    /// line names them, and the gateways the loop dials.  A report that stdout
    /// refuses is lost, as the C++ x2read's is.
    fn progress_report(&mut self) {
        let now = Instant::now();
        let dt = now.duration_since(self.last.at).as_secs_f64().max(1e-10);
        let line = format!(
            "report.x2read{}{}{}{}{}{}{}{}{}{}{}",
            algo_lib::keyval("id", &self.id),
            algo_lib::keyval("stream", &self.stream_text()),
            algo_lib::keyval("gw", &self.gw),
            algo_lib::keyval(
                "msg_sec",
                &algo_lib::double((self.nmsg - self.last.nmsg) as f64 / dt)
            ),
            algo_lib::keyval(
                "mb_sec",
                &algo_lib::double((self.nbyte - self.last.nbyte) as f64 / dt / 1e6)
            ),
            algo_lib::keyval("tot_bytes", &self.nbyte.to_string()),
            algo_lib::keyval("tot_msgs", &self.nmsg.to_string()),
            algo_lib::keyval(
                "elapsed",
                &algo_lib::double(now.duration_since(self.start_time).as_secs_f64())
            ),
            algo_lib::keyval("time", &algo_lib::untime(SystemTime::now())),
            algo_lib::keyval("n_connect", &self.log.nlogin().to_string()),
            algo_lib::keyval("n_disconnect", &self.log.ndrop().to_string()),
        );
        let _ = writeln!(self.out, "{line}").and_then(|()| self.out.flush());
        self.last = Sample {
            at: now,
            nmsg: self.nmsg,
            nbyte: self.nbyte,
        };
    }

    /// Ends the run, with the error TEXT when it failed: the x2cli library
    /// leaves, and the loop returns.
    fn finish(&mut self, c: &mut Client, error: Option<String>) {
        if !self.done {
            self.done = true;
            self.error = error;
            self.log.leave();
            let _ = c.leave();
        }
    }

    /// Ends the run once every open has ended and every read is done
    /// (AllDoneQ).
    fn done_maybe(&mut self, c: &mut Client) {
        if self.specs.iter().all(|s| s.ended) && self.fetches.iter().all(|f| f.done) {
            self.finish(c, None);
        }
    }

    /// Takes the first login (AuthOkCb, SendOpenStream): opens every stream,
    /// one open per stream the command line names.  The x2cli library opens
    /// each stream again after a lost connection and carries its fetch on from
    /// where it got to, so the opens go out once.
    fn auth_ok(&mut self, c: &mut Client) {
        self.asked = true;
        for i in 0..self.specs.len() {
            let id = c.request_id();
            self.specs[i].open = Some(id);
            if let Err(r) = c.open(id, &self.specs[i].name, Openmode::read, 0) {
                self.finish(c, Some(x2tool::refusal_text("open", r)));
                return;
            }
        }
    }

    /// Returns the index of the stream whose open has request id ID and has
    /// not ended.
    fn open_of(&self, id: RequestId) -> Option<usize> {
        self.specs
            .iter()
            .position(|s| s.open == Some(id) && !s.ended)
    }

    /// Returns the index of the read whose fetch has request id ID.
    fn fetch_of(&self, id: RequestId) -> Option<usize> {
        self.fetches.iter().position(|f| f.req == Some(id))
    }

    /// Takes an answer to the open of stream I (In_GUOpenStreamResponseMsg,
    /// OpenAnswer): the open's range resolves against where the answer says a
    /// reader starts, START, and the stream's EOF, and the stream SID gets a
    /// read.  A read that the stream already has, of another stream on the
    /// command line or of the same open sent again after a lost connection,
    /// takes the new end while its fetch has not gone out.
    fn opened(&mut self, i: usize, sid: StreamId, start: u64, eof: u64) {
        let spec = &mut self.specs[i];
        spec.opened = true;
        let (beg, end) = lib_x2prot::msgrange_resolve(&spec.range, eof as i64, start as i64);
        // a range that follows the tail resolves its end to i64::MAX, and a
        // fetch that follows the tail ends at x2::TAIL
        let end = if spec.range.follow {
            x2::TAIL
        } else {
            end as u64
        };
        let beg = beg as u64;
        match self.fetches.iter_mut().find(|f| f.sid == sid) {
            Some(f) if f.req.is_none() => (f.end, f.live) = (end, end > eof),
            Some(_) => {}
            None => self.fetches.push(Fetch {
                name: spec.name.clone(),
                sid,
                next: beg,
                end,
                live: end > eof,
                req: None,
                done: false,
            }),
        }
    }

    /// Takes the end of the open of stream I (In_GUEndRequestMsg,
    /// IssueHeldWork): every read whose fetch has not gone out fetches its
    /// range, and a read whose range is empty is done.  An open that ended with
    /// an error, or answered no stream, ends the run.
    fn open_end(&mut self, c: &mut Client, i: usize, retcode: i32, text: &[u8]) {
        self.specs[i].ended = true;
        if retcode != 0 {
            let text = String::from_utf8_lossy(text);
            let error = format!("x2: refused: open ended with code {retcode}: {text}");
            self.finish(c, Some(error));
            return;
        }
        if !self.specs[i].opened {
            let error = format!("x2: refused: no stream matches {:?}", self.specs[i].name);
            self.finish(c, Some(error));
            return;
        }
        let mut flags = FetchFlags::default();
        flags.set_acklevel(1);
        for k in 0..self.fetches.len() {
            let f = &self.fetches[k];
            if f.req.is_some() || f.done {
                continue;
            }
            if f.next >= f.end {
                self.fetches[k].done = true;
                continue;
            }
            let id = c.request_id();
            let (sid, next, end) = (f.sid, f.next, f.end);
            self.fetches[k].req = Some(id);
            if let Err(r) = c.fetch(id, sid, next, end, flags) {
                self.finish(c, Some(x2tool::refusal_text("fetch", r)));
                return;
            }
        }
        self.done_maybe(c);
    }

    /// Prints each message of a record that read K's fetch delivered and that
    /// lies in its range, and marks the read done once its range is read
    /// (In_Txnmsg).  A read past the eof flushes the record's lines, so each
    /// record prints as it comes.
    fn records(&mut self, c: &mut Client, k: usize, r: &x2gen::x2::UARecordsMsg<'_>) {
        let sid = self.fetches[k].sid;
        let mut done = false;
        for rec in x2::messages(r, sid) {
            let f = &mut self.fetches[k];
            if rec.seq < f.next {
                continue;
            }
            if rec.seq >= f.end {
                done = true;
                break;
            }
            f.next = rec.seq + 1;
            self.nmsg += 1;
            self.nbyte += rec.payload.len() as u64;
            if self.human {
                let field;
                let line = if self.field.is_empty() {
                    rec.data
                } else {
                    let val = self
                        .schema
                        .field(c, rec.payload, &self.field, Fieldkind::any);
                    field = x2::fieldval_text(&val);
                    field.as_bytes()
                };
                let wrote = self
                    .out
                    .write_all(line)
                    .and_then(|()| self.out.write_all(b"\n"));
                if let Err(e) = wrote {
                    self.finish(c, Some(format!("x2: {e}")));
                    return;
                }
            }
        }
        let f = &mut self.fetches[k];
        if self.human
            && f.live
            && let Err(e) = self.out.flush()
        {
            self.finish(c, Some(format!("x2: {e}")));
            return;
        }
        if done || f.next >= f.end {
            f.done = true;
            self.done_maybe(c);
        }
    }
}

impl Handler for Reader {
    /// Takes event EV.  Under -schema:lazy the loader takes it first, and hands
    /// on the events to act on, holding a record back until the layouts it
    /// needs arrive, as lib_x2cli's loader parks one.
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        if !self.lazy {
            self.take(c, ev);
            return;
        }
        let mut schema = std::mem::take(&mut self.schema);
        let held = schema.handle(c, &ev);
        self.schema = schema;
        for h in &held {
            self.take(c, h.event());
        }
    }
}

impl Reader {
    /// Takes event EV, as the C++ x2read's handlers take the messages
    /// lib_x2cli hands them.
    fn take(&mut self, c: &mut Client, ev: Event<'_>) {
        self.log.event(&ev);
        self.take_id(c);
        if self.done {
            return;
        }
        match ev {
            Event::AuthOk { .. } if !self.asked => self.auth_ok(c),
            Event::Opened(m) => {
                if let Some(i) = self.open_of(m.request_id) {
                    self.opened(i, m.stream_id, m.beg_seq, m.eof);
                }
            }
            Event::OpenEnd(m) => {
                if let Some(i) = self.open_of(m.request_id) {
                    self.open_end(c, i, m.retcode, m.text);
                }
            }
            // the gateway refused an open, a read reopen, or a fetch
            Event::GwError(m)
                if self.specs.iter().any(|s| s.open == Some(m.request_id))
                    || self.fetch_of(m.request_id).is_some() =>
            {
                x2tool::print_gw_error("x2read", m.reason, m.text);
                self.finish(c, Some(String::new()));
            }
            Event::Records(r) => {
                if let Some(k) = self.fetch_of(r.request_id) {
                    self.records(c, k, &r);
                }
            }
            // In_GapMsg: the positions up to the gap's end hold no record for
            // this reader, and a read whose range the gap finishes is done
            Event::Gap(m) => {
                if let Some(k) = self.fetch_of(m.request_id) {
                    let f = &mut self.fetches[k];
                    f.next = f.next.max(m.end);
                    if f.next >= f.end {
                        f.done = true;
                        self.done_maybe(c);
                    }
                }
            }
            Event::FetchEnd(m) => {
                if let Some(k) = self.fetch_of(m.request_id) {
                    if m.retcode != 0 {
                        let text = String::from_utf8_lossy(m.text);
                        let error = format!(
                            "x2: refused: the read of {} ended with code {}: {text}",
                            self.fetches[k].name, m.retcode
                        );
                        self.finish(c, Some(error));
                    } else {
                        self.fetches[k].done = true;
                        self.done_maybe(c);
                    }
                }
            }
            _ => {}
        }
    }
}

/// Reads the command line, the streams and their ranges, and prints what it
/// read.
fn run() -> Result<(), String> {
    let known = [
        "gw",
        "stream",
        "format",
        "report",
        "progress",
        "q",
        "conn_max_retry",
        "conn_backoff",
        "conn_timeout",
        "token",
        "user",
        "r",
        "env",
        "schema",
        "field",
        "watch",
    ];
    let cmd = x2tool::parse(x2::args().into_iter(), &known)?;
    // amc writes an enum option even at its default, so these come with every
    // command line a test builds; only their defaults are carried out
    let schema = cmd.str("schema", "none");
    if schema != "none" && schema != "lazy" {
        return Err(format!("-schema:{schema} is not supported"));
    }
    // the empty -watch prints as its number, 0
    let watch = cmd.str("watch", "");
    if !watch.is_empty() && watch != "0" {
        return Err(format!("-watch:{watch} is not supported"));
    }
    let mut streams = cmd.list("stream");
    streams.extend(cmd.pos.iter().cloned());
    if streams.is_empty() {
        return Err("no stream to read".to_string());
    }
    let format = cmd.str("format", "human");
    if format != "human" && format != "none" {
        return Err(format!("-format:{format} is not supported"));
    }
    let report = cmd.flag("report")?;
    let progress = cmd.secs("progress", 0.0)?;
    // the C++ x2read prints no text beside output that is not text
    let quiet = cmd.flag("q")? || format == "none";
    let mut specs = Vec::new();
    for text in &streams {
        let (ok, name, rngstr, keyspec) = lib_x2prot::split_key_addr(text);
        if !ok {
            return Err(format!("bad key address {text}"));
        }
        if keyspec.keyed {
            return Err(format!("key address {text}: read it with the C++ x2read"));
        }
        let range = if rngstr.is_empty() {
            FOLLOW_ALL
        } else {
            match lib_x2prot::msgrange_parse_str(&rngstr) {
                (true, range) => range,
                (false, _) => return Err(format!("bad range {rngstr}")),
            }
        };
        specs.push(Spec {
            text: text.clone(),
            name,
            range,
            open: None,
            opened: false,
            ended: false,
        });
    }
    let opts = x2tool::options(&cmd, "x2read", "random")?;
    let start_time = Instant::now();
    let mut reader = Reader {
        specs,
        fetches: Vec::new(),
        // the C++ x2read names the gateways it resolved, as it dials them
        gw: opts.gw.join(","),
        id: String::new(),
        start_time,
        last: Sample {
            at: start_time,
            nmsg: 0,
            nbyte: 0,
        },
        human: format == "human",
        field: cmd.str("field", "").to_string(),
        schema: x2::Schema::new(),
        lazy: schema == "lazy",
        asked: false,
        nmsg: 0,
        nbyte: 0,
        out: BufWriter::with_capacity(1 << 20, io::stdout().lock()),
        done: false,
        error: None,
        log: ConnLog::new("x2read", quiet, &opts),
    };
    let mut inputs = vec![
        x2tool::stop_on_signal(|r: &mut Reader, c: &mut Client| r.finish(c, None))
            .map_err(|e| format!("x2: {e}"))?,
    ];
    if !progress.is_zero() {
        // a thread of its own keeps the time and touches the queue alone, and
        // it ends once the loop has ended.  The queue holds one item when the
        // loop starts, so the first report prints then, as the C++ x2read's
        // recurring timer first runs at once.
        let (input, feed) = Input::queue(
            |r: &mut Reader, c: &mut Client, ()| {
                r.take_id(c);
                r.progress_report();
            },
            |_, _| {},
        );
        feed.send(());
        std::thread::spawn(move || {
            std::thread::sleep(progress);
            while feed.send(()) {
                std::thread::sleep(progress);
            }
        });
        inputs.push(input);
    }
    let ret = x2::run(&opts, &mut reader, inputs);
    let reported = reader.log.end(&ret);
    // the C++ x2read prints the final report once its main loop ends, with the
    // rates over the whole run
    if report || !progress.is_zero() {
        reader.last = Sample {
            at: reader.start_time,
            nmsg: 0,
            nbyte: 0,
        };
        reader.progress_report();
    }
    match reader.error.take() {
        Some(text) => return Err(text),
        None if reported => return Err(String::new()),
        None => ret.map_err(|e| e.to_string())?,
    }
    reader.out.flush().map_err(|e| e.to_string())?;
    Ok(())
}

fn main() -> ExitCode {
    match run() {
        Ok(()) => ExitCode::SUCCESS,
        // a refusal, or the end of the dials, printed its own line
        Err(text) if text.is_empty() => ExitCode::FAILURE,
        Err(text) => {
            eprintln!("x2read.error {text:?}");
            ExitCode::FAILURE
        }
    }
}
