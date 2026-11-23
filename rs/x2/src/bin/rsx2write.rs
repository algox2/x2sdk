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
// Source: rs/x2/src/bin/rsx2write.rs
//

//! rsx2write is the Rust x2write: it takes the C++ x2write's command line and
//! does what that x2write does with it, so a test may run either.  It publishes
//! each line of its input as one record on a stream, skipping an empty line,
//! closes the stream once the input ends, and exits once the gateway has
//! answered the close, which it does after every record is sequenced.  It
//! carries the options below and refuses any other.
//!
//! ```text
//! rsx2write [-gw:<gateways>] [<stream>] [-mode:lane] [-payload:text] [-in_file:FILE]
//!           [-max_batch_size:N] [-printacks:N] [-q] [-conn_max_retry:N]
//!           [-conn_backoff:SEC] [-conn_timeout:SEC] [-token:TOKEN] [-user:USER] [-r] [-env:ENV]
//! ```
//!
//! The stream defaults to /public/anon, and a pattern writes every stream it
//! selects, a record each in turn.  -max_batch_size is taken and changes
//! nothing the gateway sees.
//!
//! The tool runs on the loop, and each handler stands for a handler of the C++
//! x2write (cpp/x2write/main.cpp), whose name its comment gives.  It writes in
//! lane mode, as the C++ x2write does by default, and keeps no record once it
//! is published.  After a lost connection the x2cli library opens the stream
//! again, and the tool judges the eof that the reopen answers as the C++
//! x2write does, when the answer arrives.  An eof below the seqno past the
//! tool's last record means that the records published into the outage reached
//! no sequencer, so the tool prints x2write.gap and exits 1.  Otherwise it
//! publishes on from the eof and prints x2write.resume_unverified, since a lane
//! eof counts every writer of the stream and confirms none of this tool's
//! records.  It prints the lines that lib_x2cli prints about the C++ x2write's
//! connection.

// the writer leaves the report of x2read, and the values it prints, to x2read
#[allow(dead_code)]
mod x2tool;

use std::fs::File;
use std::io::{self, BufRead, BufReader};
use std::process::ExitCode;

use x2::{Client, Event, Handler, Input};
use x2gen::x2::{Closereason, Openmode, Refusal, RequestId, StreamId, UAWriteEndMsg};

use x2tool::ConnLog;

/// The bytes the client may hold for the gateway before the tool stops taking
/// input, as the C++ x2write's OutRoomQ.
const OUT_ROOM: usize = 64 << 20;

/// A stream the open answered: its name, its id, the seqno of its next record
/// (the C++ x2write's next_id), whether the write role is open on the current
/// connection, and whether its close is out.
struct Stream {
    name: String,
    sid: StreamId,
    next: u64,
    open: bool,
    closing: bool,
}

/// The tool's state, as the C++ x2write keeps it in x2write::_db.
struct Writer {
    /// The stream name or pattern to open.
    name: String,
    /// The open, made at the first login (SendOpenStream).
    open: Option<RequestId>,
    /// The streams the open answered, sorted by name at its end, and the next
    /// one to publish on (cd_stream).
    streams: Vec<Stream>,
    rr: usize,
    /// The open ended with streams: the input may flow (stream_opened).
    started: bool,
    /// A record pubcredit had no room for, with the stream it goes on; it goes
    /// again at PubRoom, or after a reopen.
    room: Option<(usize, Vec<u8>)>,
    /// The tool is ending, with this exit code.
    leaving: bool,
    exit: u8,
    /// The error that ends the tool, printed as x2write.error.
    error: Option<String>,
    /// The lines about the connection.
    log: ConnLog,
}

/// Returns the line that the C++ x2write prints when the stream NAME, to which
/// it published up to SENT, the seqno past its last record, opens again at EOF
/// (In_GUOpenStreamResponseMsg for a stream it already writes).  An eof below
/// SENT is a hole in the stream, and the x2write.gap line comes back as the
/// error that ends the tool.  Otherwise the tool publishes on from EOF, and the
/// x2write.resume_unverified line says that a lane eof confirms none of its
/// records.
fn reopen_line(name: &str, eof: u64, sent: u64) -> Result<String, String> {
    let name = algo_lib::ssim_val(name);
    if eof < sent {
        return Err(format!(
            "x2write.gap  name:{name}  held:{eof}  sent:{sent}  nrecord:{}  comment:{}",
            sent - eof,
            algo_lib::ssim_val("records published into the outage reached no sequencer")
        ));
    }
    Ok(format!(
        "x2write.resume_unverified  name:{name}  held:{eof}  sent:{sent}  comment:{}",
        algo_lib::ssim_val(
            "a lane eof counts every writer, so this resume cannot confirm the stream is whole"
        )
    ))
}

impl Writer {
    /// Returns a writer of the stream or pattern NAME, which prints the lines
    /// about its connection to LOG.
    fn new(name: String, log: ConnLog) -> Writer {
        Writer {
            name,
            open: None,
            streams: Vec::new(),
            rr: 0,
            started: false,
            room: None,
            leaving: false,
            exit: 0,
            error: None,
            log,
        }
    }

    /// Ends the tool with exit code EXIT, once (ReqExit): the x2cli library
    /// leaves, and the loop returns.
    fn exit(&mut self, c: &mut Client, exit: u8) {
        if !self.leaving {
            self.leaving = true;
            self.exit = exit;
            self.log.leave();
            let _ = c.leave();
        }
    }

    /// Ends the tool with the error TEXT, which main prints as x2write.error.
    fn fail(&mut self, c: &mut Client, text: String) {
        if !self.leaving {
            self.error = Some(text);
        }
        self.exit(c, 1);
    }

    /// Returns true while the tool takes input: the open ended with streams,
    /// every stream is open on the connection, no record waits for room, and
    /// the client holds less than OUT_ROOM for the gateway (OutRoomQ,
    /// PubReadyQ).
    fn ready(&self, c: &Client) -> bool {
        self.started
            && !self.leaving
            && self.room.is_none()
            && self.streams.iter().all(|st| st.open)
            && c.queued() < OUT_ROOM
    }

    /// Exits once the input ended and every close is answered (ExitMaybe).
    fn exit_maybe(&mut self, c: &mut Client, eof: bool) {
        if eof && self.streams.iter().all(|st| !st.closing) {
            self.exit(c, 0);
        }
    }

    /// Publishes the record REC on stream I at its next seqno (PubWrite).  A
    /// record pubcredit has no room for waits in ROOM for PubRoom; any other
    /// refusal ends the tool.
    fn publish(&mut self, c: &mut Client, i: usize, rec: Vec<u8>) {
        let st = &mut self.streams[i];
        match c.publish(st.sid, st.next, &rec) {
            Ok(()) => st.next += 1,
            Err(r) if r.why == Refusal::why_no_room => self.room = Some((i, rec)),
            Err(r) => self.fail(c, x2tool::refusal_text("publish", r)),
        }
    }

    /// Publishes the input line LINE as one x2.RawMsg on the next stream in
    /// turn, and skips an empty line (cd_fdin_read_Step, PubMsg).
    fn line(&mut self, c: &mut Client, line: Vec<u8>) {
        if line.is_empty() || self.streams.is_empty() {
            return;
        }
        let i = self.rr;
        self.rr = (self.rr + 1) % self.streams.len();
        self.publish(c, i, x2::raw_record(&line));
    }

    /// The input ended, with the error ERR (cd_fdin_eof_Step, CloseStreams):
    /// every stream is closed for writing, and the tool exits once the gateway
    /// answers every close, which it does once the stream's records are
    /// sequenced.
    fn input_end(&mut self, c: &mut Client, err: Option<io::Error>) {
        if let Some(e) = err {
            self.fail(c, format!("x2: {e}"));
            return;
        }
        for st in &mut self.streams {
            st.closing = c.close_stream(st.sid).is_ok();
        }
        self.exit_maybe(c, true);
    }

    /// Takes an answer of the open (In_GUOpenStreamResponseMsg): a new stream
    /// publishes from the eof it answers.  A stream the tool writes already
    /// answers again after a lost connection, and the tool judges the eof:
    /// below the seqno past its last record is a gap, which ends the tool, and
    /// otherwise the tool publishes on from the eof, unverified.  A record
    /// that waited for room goes out at the new eof.
    fn opened(&mut self, c: &mut Client, name: &str, sid: StreamId, eof: u64) {
        let i = match self.streams.iter().position(|st| st.name == name) {
            Some(i) => {
                let sent = self.streams[i].next;
                match reopen_line(name, eof, sent) {
                    Ok(line) => eprintln!("{line}"),
                    Err(line) => {
                        eprintln!("{line}");
                        self.exit(c, 1);
                        return;
                    }
                }
                i
            }
            None => {
                self.streams.push(Stream {
                    name: name.to_string(),
                    sid,
                    next: 0,
                    open: false,
                    closing: false,
                });
                self.streams.len() - 1
            }
        };
        let st = &mut self.streams[i];
        st.next = eof;
        st.open = true;
        if let Some((k, rec)) = self.room.take() {
            self.publish(c, k, rec);
        }
    }

    /// Takes the end of the open (In_GUEndRequestMsg): with streams answered,
    /// the input flows; with none, the tool ends.
    fn open_end(&mut self, c: &mut Client, retcode: i32, text: &[u8]) {
        if retcode != 0 {
            let text = String::from_utf8_lossy(text);
            self.fail(
                c,
                format!("x2: refused: open ended with code {retcode}: {text}"),
            );
        } else if self.streams.is_empty() {
            self.fail(c, format!("x2: refused: no stream matches {:?}", self.name));
        } else {
            self.streams.sort_by(|a, b| a.name.cmp(&b.name));
            self.started = true;
        }
    }
}

impl Handler for Writer {
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        self.log.event(&ev);
        match ev {
            // AuthOkCb: open the streams, on the first login only; the x2cli
            // library opens them again after a lost connection
            Event::AuthOk { .. } if self.open.is_none() => {
                let id = c.request_id();
                self.open = Some(id);
                if let Err(r) = c.open(id, &self.name, Openmode::lane, 0) {
                    self.fail(c, x2tool::refusal_text("open", r));
                }
            }
            Event::Opened(m) if Some(m.request_id) == self.open => {
                let name = String::from_utf8_lossy(m.name).into_owned();
                self.opened(c, &name, m.stream_id, m.eof);
            }
            Event::OpenEnd(m) if Some(m.request_id) == self.open => {
                self.open_end(c, m.retcode, m.text);
            }
            // the gateway refused the open
            Event::GwError(m) if Some(m.request_id) == self.open => {
                x2tool::print_gw_error("x2write", m.reason, m.text);
                self.exit(c, 1);
            }
            Event::Disconnected { .. } => {
                for st in &mut self.streams {
                    st.open = false;
                }
            }
            Event::PubRoom(m) => {
                if let Some((k, rec)) = self
                    .room
                    .take_if(|(k, _)| self.streams[*k].sid == m.stream_id)
                {
                    self.publish(c, k, rec);
                }
            }
            // In_GUCloseStreamMsg: lib_x2cli reports a gateway close of the
            // write role as stream_closed, and x2write exits 1, since no
            // record of its can land after it
            Event::WriteEnd(m) if m.why == UAWriteEndMsg::why_closed => {
                if !self.leaving {
                    x2tool::print_stream_closed("x2write", m.stream_id, m.closereason);
                }
                self.exit(c, 1);
            }
            // a refused write reopen
            Event::WriteEnd(m) => {
                if !self.leaving {
                    x2tool::print_gw_error("x2write", m.reason, m.text);
                }
                self.exit(c, 1);
            }
            // the answer to the tool's close retires its stream
            Event::Closed(m) if m.reason == Closereason::userreq => {
                for st in &mut self.streams {
                    if st.sid == m.stream_id {
                        st.closing = false;
                    }
                }
                self.exit_maybe(c, true);
            }
            Event::Closed(m) => {
                if !self.leaving {
                    x2tool::print_stream_closed("x2write", m.stream_id, m.reason);
                }
                self.exit(c, 1);
            }
            // In_GUAckMsg: a record the gateway refused, which the producer
            // cannot recover from
            Event::Rejected(m) => {
                let dup = m.reason == x2gen::x2::Reason::Duplicate_seqno;
                if !dup && !self.leaving {
                    x2tool::print_reject("x2write", m.stream_id, m.beg, m.reason);
                    self.exit(c, 1);
                }
            }
            _ => {}
        }
    }
}

/// Reads the command line and publishes the input, a record per line.  A line
/// keeps every byte but its newline, as the C++ x2write's does.  Returns the
/// exit code.
fn run() -> Result<u8, String> {
    let known = [
        "gw",
        "stream",
        "mode",
        "payload",
        "in_file",
        "max_batch_size",
        "printacks",
        "q",
        "conn_max_retry",
        "conn_backoff",
        "conn_timeout",
        "token",
        "user",
        "r",
        "env",
    ];
    let cmd = x2tool::parse(x2::args().into_iter(), &known)?;
    let mut streams = cmd.list("stream");
    streams.extend(cmd.pos.iter().cloned());
    if streams.len() > 1 {
        return Err(format!("one stream to write, got {}", streams.len()));
    }
    let stream = streams
        .pop()
        .filter(|s| !s.is_empty())
        .unwrap_or("/public/anon".into());
    let mode = cmd.str("mode", "lane");
    if mode != "lane" {
        return Err(format!("-mode:{mode} is not supported"));
    }
    let payload = cmd.str("payload", "text");
    if payload != "text" {
        return Err(format!("-payload:{payload} is not supported"));
    }
    // the C++ x2write prints acks unless told not to, and this one prints none
    let printacks = cmd.str("printacks", "Y");
    if !matches!(printacks.as_str(), "N" | "false" | "0") {
        return Err(format!(
            "-printacks:{printacks} is not supported; pass -printacks:N"
        ));
    }
    let quiet = cmd.flag("q")?;
    let input: Box<dyn BufRead + Send> = match cmd.str("in_file", "-").as_str() {
        "-" => Box::new(BufReader::new(io::stdin())),
        file => Box::new(BufReader::new(
            File::open(file).map_err(|e| format!("{file}: {e}"))?,
        )),
    };
    let opts = x2tool::options(&cmd, "x2write", "lb")?;
    let mut w = Writer::new(stream, ConnLog::new("x2write", quiet, &opts));
    let lines = Input::lines(input, Writer::line, Writer::input_end).gate(Writer::ready);
    let ret = x2::run(&opts, &mut w, vec![lines]);
    let reported = w.log.end(&ret);
    if let Some(text) = w.error {
        return Err(text);
    }
    if reported {
        return Err(String::new());
    }
    ret.map_err(|e| e.to_string())?;
    Ok(w.exit)
}

fn main() -> ExitCode {
    match run() {
        Ok(code) => ExitCode::from(code),
        // the end of the dials printed its own line
        Err(text) if text.is_empty() => ExitCode::FAILURE,
        Err(text) => {
            eprintln!("x2write.error {text:?}");
            ExitCode::FAILURE
        }
    }
}

#[cfg(test)]
#[path = "../../tests/gateway/mod.rs"]
mod gateway;

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::Duration;

    /// Judge a reopen at the seqno past the tool's last record and one past
    /// it, and check that each gives the C++ x2write's resume_unverified line.
    #[test]
    fn a_lane_resume_is_unverified() {
        let line = reopen_line("/public/client/w3", 1, 1).unwrap();
        assert_eq!(
            line,
            "x2write.resume_unverified  name:/public/client/w3  held:1  sent:1  \
             comment:\"a lane eof counts every writer, so this resume cannot confirm the stream is whole\""
        );
        assert!(reopen_line("/s", 7, 3).is_ok());
    }

    /// Judge a reopen below the seqno past the tool's last record, and check
    /// that it gives the C++ x2write's gap line.
    #[test]
    fn a_reopen_below_the_records_sent_is_a_gap() {
        assert_eq!(
            reopen_line("/public/client/w3", 1, 3),
            Err(
                "x2write.gap  name:/public/client/w3  held:1  sent:3  nrecord:2  \
                 comment:\"records published into the outage reached no sequencer\""
                    .to_string()
            )
        );
    }

    /// Runs the tool's writer on a fake gateway that serves STORE, feeding it
    /// the lines of INPUT, and returns its exit code and error.
    fn write(store: &gateway::Gateway, input: &'static [u8]) -> (u8, Option<String>) {
        let opts = x2::Options {
            conn_backoff: Duration::ZERO,
            ..x2::Options::new(&store.addr)
        };
        let mut w = Writer::new("/s".into(), ConnLog::new("x2write", true, &opts));
        let lines = Input::lines(input, Writer::line, Writer::input_end).gate(Writer::ready);
        x2::run(&opts, &mut w, vec![lines]).unwrap();
        (w.exit, w.error)
    }

    /// Write three lines through a gateway that loses the third record with
    /// the connection and then answers the reopen at eof 2, and check that the
    /// writer judges the gap when the reopen's answer arrives:
    /// 1. Start a gateway that drops the third record it reads, and cuts the
    ///    connection at it.
    /// 2. Write three lines, then end the input.
    /// 3. Check that the writer exits 1 with no error of its own, and that
    ///    the gateway holds two records.
    #[test]
    fn a_reopen_below_the_records_sent_ends_the_writer() {
        let gw = gateway::Gateway::start();
        gw.store.lock().unwrap().lose_at = Some(2);
        let (exit, error) = write(&gw, b"a\nb\nc\n");
        assert_eq!((exit, error), (1, None));
        assert_eq!(gw.store.lock().unwrap().recs.len(), 2);
    }

    /// Write lines through a gateway that cuts the connection at the writer's
    /// close, after it sequenced every record, and check that the writer
    /// resumes at the reopen's eof, closes again and exits 0:
    /// 1. Start a gateway that cuts the connection at the first close.
    /// 2. Write four lines, then end the input.
    /// 3. Check that the writer exits 0, and that the gateway holds the four
    ///    records once each, in order.
    #[test]
    fn a_reopen_at_the_records_sent_resumes() {
        let gw = gateway::Gateway::start();
        gw.store.lock().unwrap().cut_close = true;
        let (exit, error) = write(&gw, b"a\nb\nc\nd\n");
        assert_eq!((exit, error), (0, None));
        let recs = gw.store.lock().unwrap().texts();
        assert_eq!(recs, vec!["a", "b", "c", "d"]);
    }
}
