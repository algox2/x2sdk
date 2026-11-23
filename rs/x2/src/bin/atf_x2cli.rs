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
// Source: rs/x2/src/bin/atf_x2cli.rs
//

//! atf_x2cli is the Rust client's driver for the conformance comptests.  It
//! runs the loop against the gateway -gw names, takes one app request per line
//! of stdin, and prints each event as one line on stdout, in the words and the
//! format of the C++ atf_x2cli (cpp/atf_x2cli), so one comptest drives either.
//!
//! ```text
//! atf_x2cli -gw:<host:port> [-token:TOKEN] [-cwd:DIR]
//! ```
//!
//! The requests name streams as the opens named them, a name without a leading
//! slash under -cwd, and the events print them the same way.  Ids are the app's
//! request ids, which the test picks:
//!
//! ```text
//! open <id> <mode> <stream> [<replica>]  open STREAM in MODE (read, lane, append, held, standby)
//! end <id>                               end the open request ID
//! fetch <id> <stream> <beg> [<end>]      read STREAM from BEG to END, or follow its tail
//! abort <id>                             abort the fetch ID
//! pub <stream> <text>...                 publish each TEXT as one record, at the next seqnos
//! fill <stream> <n> <bytes>              publish N records of BYTES bytes each, at the next seqnos
//! replay <stream> <from>                 publish again every record from seqno FROM on
//! seek <stream> <seq>                    publish the next record at seqno SEQ
//! puback <id> <stream> <text>            publish TEXT with an ack under request ID
//! sync <stream>                          ask where STREAM ends
//! close <stream>                         close STREAM
//! cmd <id> <text>...                     send TEXT as an x2 command under request ID, as it is
//! pubtype <stream> <type> <text>         publish one message of the app's type number TYPE, body TEXT
//! appmsg <file>                          register the openacr layout FILE holds
//! ```
//!
//! The end of stdin ends the process.  A reason prints as its number.  The x2cli
//! library refuses some requests that lib_x2cli carries out; a refusal prints
//! refused.  A pubcredit refusal is the app's to wait out, so the driver
//! publishes again from the refused record once PubRoom comes, and takes no
//! line of stdin meanwhile, as an app whose publish blocks.  lib_x2cli sends
//! the same requests in the same order behind the records.
//!
//! The loop takes each line of stdin and each frame of the gateway in the
//! order they arrive.  A test sends a request and then makes the gateway act,
//! so the request reaches the x2cli library before the frames that the gateway
//! sends after it.

// the driver takes the command line and the gateway, and leaves the rest of
// what the tools share
#[allow(dead_code)]
#[path = "x2tool/mod.rs"]
mod x2tool;

use std::collections::{HashMap, HashSet};
use std::io::{self, BufReader, Write};
use std::process::ExitCode;
use std::time::Duration;

use x2::{Client, Event, Handler, Input, Options, TAIL};
use x2gen::Encode;
use x2gen::ams::{ProcId, Proctype};
use x2gen::x2::{
    Closereason, FetchFlags, GUCmdOutputMsg, GUEndRequestMsg, Openmode, RawMsg, Refusal, RequestId,
    StreamId, UASyncEndMsg, UAWriteEndMsg, UGCmdMsg,
};

/// A stream an open answered: its name, its id, the producer's next seqno
/// after a write open, the text of each record published by seqno, and the
/// seqno a pubcredit refusal stopped at while it waits for PubRoom.
struct Stream {
    name: String,
    sid: StreamId,
    write: bool,
    next_seq: u64,
    source: Vec<String>,
    room_seq: u64,
    room_wait: bool,
}

/// The driver: the streams the opens named, what each fetch reads, and how
/// the run ends.  The C++ driver keeps the same, as atf_x2cli.FStream and
/// atf_x2cli.FFetch.
struct Driver {
    cwd: String,
    streams: Vec<Stream>,
    /// The app's values the driver asked a fetch under.
    fetched: HashSet<u64>,
    /// The index of the stream each fetch reads, by the fetch's app's value.
    fetches: HashMap<u64, usize>,
    /// The stream whose gateway close the event before told a write holder,
    /// so the WriteEnd of the next write holder prints nothing more.
    write_close: Option<StreamId>,
    /// Stdin ended and the driver left, so it prints nothing more.
    leaving: bool,
    /// The x2cli library ended for good, as lib_x2cli ends when its passes
    /// over -gw run out, and the driver leaves with exit code 1.
    ended: bool,
}

/// Returns the proc id of the app's request ids, x2cli-0-0's, as the C++
/// driver's.
fn app_proc() -> ProcId {
    let mut ret = ProcId::default();
    ret.set_proctype(Proctype::x2cli.value);
    ret
}

/// Returns the app's request id of the test's value VALUE (AppRequestId).
fn app_id(value: u64) -> RequestId {
    RequestId {
        proc_id: app_proc(),
        value,
    }
}

/// Returns the test's value of request id ID, or 0 for an id the test did not
/// pick: the gateway's, or the x2cli library's own (GetAppValue).
fn app(id: RequestId) -> u64 {
    if id.proc_id == app_proc() {
        id.value
    } else {
        0
    }
}

/// Returns the text of record SEQ of a fill: SIZE bytes of one letter, which
/// the seqno picks.
fn fill_text(seq: u64, size: u64) -> String {
    char::from(b'a' + (seq % 26) as u8)
        .to_string()
        .repeat(size as usize)
}

/// Returns KEY and VALUE as the C++ tools print a field of a line.
fn keyval(key: &str, value: impl ToString) -> String {
    format!("  {key}:{}", algo_lib::ssim_val(&value.to_string()))
}

/// Returns the number in WORD, or 0.
fn num(word: &str) -> u64 {
    word.parse().unwrap_or(0)
}

/// Prints one event line: the event's name and its fields.
fn print(event: &str, fields: &[String]) {
    let mut out = io::stdout().lock();
    let _ = writeln!(out, "atf_x2cli.{event}{}", fields.concat());
}

/// Prints that request VERB on stream NAME was not carried out (Refuse).
fn refuse(verb: &str, name: &str) {
    print("refused", &[keyval("verb", verb), keyval("name", name)]);
}

impl Driver {
    /// Returns the full name of NAME: a name without a leading slash is under
    /// -cwd (GetFullName).
    fn full_name(&self, name: &str) -> String {
        if !self.cwd.is_empty() && !name.starts_with('/') {
            format!("{}/{name}", self.cwd)
        } else {
            name.to_string()
        }
    }

    /// Returns NAME as the events print it: under -cwd, without the directory
    /// (GetShownName).
    fn shown_name(&self, name: &str) -> String {
        let dir = format!("{}/", self.cwd);
        match name.strip_prefix(&dir) {
            Some(rest) if !self.cwd.is_empty() => rest.to_string(),
            _ => name.to_string(),
        }
    }

    /// Returns the index of the stream named NAME, relative to -cwd
    /// (FindStream).
    fn find(&self, name: &str) -> Option<usize> {
        let full = self.full_name(name);
        self.streams.iter().position(|st| st.name == full)
    }

    /// Returns the name an event prints for stream SID, or the id itself
    /// when no answer named it (GetStreamName).
    fn sid_name(&self, sid: StreamId) -> String {
        match self.streams.iter().find(|st| st.sid == sid) {
            Some(st) => self.shown_name(&st.name),
            None => sid.value.to_string(),
        }
    }

    /// Returns the index of the stream named NAME when a write open of it was
    /// answered (GetPubConn).
    fn writer(&self, name: &str) -> Option<usize> {
        self.find(name).filter(|&i| self.streams[i].write)
    }

    /// Returns true while a stream waits for PubRoom after a pubcredit
    /// refusal, so the driver takes no request.
    fn waiting(&self) -> bool {
        self.streams.iter().any(|st| st.room_wait)
    }

    /// Publishes the record that stream I's source holds at seqno SEQ, for
    /// request VERB, and moves its cursor past it (SendRecord).  A pubcredit
    /// refusal keeps the seqno, and PubRoom publishes again from there; any
    /// other refusal prints.
    fn send(&mut self, c: &mut Client, i: usize, seq: u64, verb: &str) {
        self.streams[i].next_seq = seq + 1;
        if self.streams[i].room_wait {
            return;
        }
        let rec = x2::raw_record(self.streams[i].source[seq as usize].as_bytes());
        match c.publish(self.streams[i].sid, seq, &rec) {
            Err(r) if r.why == Refusal::why_no_room => {
                self.streams[i].room_seq = seq;
                self.streams[i].room_wait = true;
            }
            Err(_) => refuse(verb, &self.shown_name(&self.streams[i].name)),
            Ok(()) => {}
        }
    }

    /// Keeps TEXT as the record at stream I's next seqno, and sends it for
    /// the request VERB (PublishText).
    fn publish(&mut self, c: &mut Client, i: usize, text: String, verb: &str) {
        let seq = self.streams[i].next_seq;
        let st = &mut self.streams[i];
        if st.source.len() as u64 <= seq {
            st.source.resize(seq as usize + 1, String::new());
        }
        st.source[seq as usize] = text;
        self.send(c, i, seq, verb);
    }

    /// Runs the request LINE (RunCmd).  A line naming no request prints
    /// badcmd.
    fn request(&mut self, c: &mut Client, line: &str) {
        let w: Vec<&str> = line.split_whitespace().collect();
        let arg = |i: usize| w.get(i).copied().unwrap_or("");
        match arg(0) {
            // open <id> <mode> <stream> [<replica>]
            "open" => {
                let mode = match arg(2) {
                    "lane" => Openmode::lane,
                    "append" => Openmode::append,
                    "held" => Openmode::held,
                    "standby" => Openmode::standby,
                    _ => Openmode::read,
                };
                let replica = arg(4).bytes().next().unwrap_or(0);
                let id = num(arg(1));
                if c.open(app_id(id), self.full_name(arg(3)), mode, replica)
                    .is_err()
                {
                    refuse("open", "");
                }
            }
            // end <id>
            "end" => {
                if c.close_open(app_id(num(arg(1)))).is_err() {
                    refuse("end", arg(1));
                }
            }
            // fetch <id> <stream> <beg> [<end>]
            "fetch" => {
                let id = num(arg(1));
                let end = if arg(4).is_empty() { TAIL } else { num(arg(4)) };
                let mut flags = FetchFlags::default();
                flags.set_acklevel(1);
                // a refusal names the stream as the events print it
                match self.find(arg(2)) {
                    Some(i) => {
                        self.fetched.insert(id);
                        let sid = self.streams[i].sid;
                        if c.fetch(app_id(id), sid, num(arg(3)), end, flags).is_ok() {
                            self.fetches.insert(id, i);
                        } else {
                            refuse("fetch", &self.shown_name(&self.streams[i].name));
                        }
                    }
                    None => refuse("fetch", arg(2)),
                }
            }
            // abort <id>
            "abort" => {
                let id = num(arg(1));
                if !self.fetched.contains(&id) || c.fetch_abort(app_id(id), b"").is_err() {
                    refuse("abort", arg(1));
                }
            }
            // pub <stream> <text>...
            "pub" => match self.writer(arg(1)) {
                Some(i) => {
                    for text in &w[2..] {
                        self.publish(c, i, text.to_string(), "pub");
                    }
                }
                None => refuse("pub", arg(1)),
            },
            // fill <stream> <n> <bytes>
            "fill" => match self.writer(arg(1)) {
                Some(i) => {
                    for _ in 0..num(arg(2)) {
                        let text = fill_text(self.streams[i].next_seq, num(arg(3)));
                        self.publish(c, i, text, "fill");
                    }
                }
                None => refuse("fill", arg(1)),
            },
            // replay <stream> <from>
            "replay" => match self.writer(arg(1)) {
                Some(i) => {
                    for seq in num(arg(2))..self.streams[i].source.len() as u64 {
                        self.send(c, i, seq, "replay");
                    }
                }
                None => refuse("replay", arg(1)),
            },
            // seek <stream> <seq>: the next record goes at seqno SEQ, as a
            // producer that restarts from an older checkpoint numbers its
            // records from there
            "seek" => match self.writer(arg(1)) {
                Some(i) => self.streams[i].next_seq = num(arg(2)),
                None => refuse("seek", arg(1)),
            },
            // puback <id> <stream> <text>
            "puback" => match self.writer(arg(2)) {
                Some(i) => {
                    let rec = x2::raw_record(w[3..].join(" ").as_bytes());
                    let sid = self.streams[i].sid;
                    if c.publish_ack(app_id(num(arg(1))), sid, &rec).is_err() {
                        refuse("puback", &self.shown_name(&self.streams[i].name));
                    }
                }
                None => refuse("puback", arg(2)),
            },
            // sync <stream>
            "sync" => {
                let taken = self
                    .find(arg(1))
                    .is_some_and(|i| c.sync(self.streams[i].sid).is_ok());
                if !taken {
                    refuse("sync", arg(1));
                }
            }
            // close <stream>
            "close" => {
                let taken = self
                    .find(arg(1))
                    .is_some_and(|i| c.close_stream(self.streams[i].sid).is_ok());
                if !taken {
                    refuse("close", arg(1));
                }
            }
            // pubtype <stream> <type> <text>: one message of the app's type
            // number, whose body after the header is the text; a replay sends
            // only the records of pub
            "pubtype" => match self.writer(arg(1)) {
                Some(i) => {
                    let text = w.get(3..).unwrap_or(&[]).join(" ");
                    let mut rec = Vec::with_capacity(8 + text.len());
                    rec.extend_from_slice(&(num(arg(2)) as u32).to_le_bytes());
                    rec.extend_from_slice(&((8 + text.len()) as u32).to_le_bytes());
                    rec.extend_from_slice(text.as_bytes());
                    let seq = self.streams[i].next_seq;
                    self.streams[i].next_seq = seq + 1;
                    let sid = self.streams[i].sid;
                    if c.publish(sid, seq, &rec).is_err() {
                        refuse("pubtype", &self.shown_name(&self.streams[i].name));
                    }
                }
                None => refuse("pubtype", arg(1)),
            },
            // appmsg <file>: a file that does not read is no layout, as
            // lib_x2cli reads an empty text, and the refusal names the file
            // without its directory
            "appmsg" => {
                let text = std::fs::read(arg(1)).unwrap_or_default();
                if c.appmsg_register(&text).is_err() {
                    refuse("appmsg", arg(1).rsplit('/').next().unwrap_or(""));
                }
            }
            // cmd <id> <text>...
            "cmd" => {
                let text = w[2..].join(" ");
                let mut frame = Vec::new();
                UGCmdMsg {
                    request_id: app_id(num(arg(1))),
                    target_proc: Default::default(),
                    payload: text.as_bytes(),
                }
                .encode_into(&mut frame);
                if c.send(&frame).is_err() {
                    refuse("cmd", arg(1));
                }
            }
            _ => print("badcmd", &[keyval("line", line)]),
        }
    }

    /// Takes the answer M to an open: remembers the stream it names, and after
    /// an answer of the write role the eof the producer publishes from
    /// (Answer).
    fn opened(&mut self, m: &x2gen::x2::UAOpenedMsg<'_>) {
        let name = String::from_utf8_lossy(m.name).to_string();
        let i = match self.streams.iter().position(|st| st.name == name) {
            Some(i) => i,
            None => {
                self.streams.push(Stream {
                    name: name.clone(),
                    sid: m.stream_id,
                    write: false,
                    next_seq: 0,
                    source: Vec::new(),
                    room_seq: 0,
                    room_wait: false,
                });
                self.streams.len() - 1
            }
        };
        if m.write {
            let st = &mut self.streams[i];
            st.write = true;
            st.next_seq = m.eof;
            st.room_wait = false;
        }
        let fields = [
            keyval("request", app(m.request_id)),
            keyval("name", self.shown_name(&name)),
            keyval("write", if m.write { "Y" } else { "N" }),
            keyval("eof", m.eof),
        ];
        print("opened", &fields);
    }

    /// Prints each message of the record R, one line each, at its position on
    /// the stream its fetch reads (PrintRecord).  A RawMsg prints its text, and
    /// any other message its type.
    fn records(&self, r: &x2gen::x2::UARecordsMsg<'_>) {
        let id = app(r.request_id);
        let Some(&i) = self.fetches.get(&id) else {
            return;
        };
        let name = self.shown_name(&self.streams[i].name);
        for rec in x2::messages(r, self.streams[i].sid) {
            let p = rec.payload;
            let typ = u32::from_le_bytes([p[0], p[1], p[2], p[3]]);
            let field = if typ == RawMsg::TYPE {
                keyval("data", String::from_utf8_lossy(rec.data))
            } else {
                keyval("type", typ)
            };
            print(
                "record",
                &[keyval("name", &name), keyval("seq", rec.seq), field],
            );
        }
    }
}

impl Handler for Driver {
    /// Prints the event EV, as the C++ driver's hooks print what lib_x2cli
    /// hands its app, and keeps what the requests after it need.
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        if self.leaving {
            return;
        }
        let last_close = self.write_close.take();
        match ev {
            Event::AuthOk { .. } => print("auth", &[]),
            Event::Disconnected { .. } => print("disconnected", &[]),
            Event::Opened(m) => self.opened(&m),
            Event::OpenEnd(m) => {
                let fields = [
                    keyval("request", app(m.request_id)),
                    keyval("retcode", m.retcode),
                ];
                print("end", &fields);
            }
            Event::FetchEnd(m) => {
                let fields = [
                    keyval("request", app(m.request_id)),
                    keyval("retcode", m.retcode),
                ];
                print("end", &fields);
            }
            Event::Records(r) => self.records(&r),
            Event::Gap(m) => {
                let fields = [
                    keyval("name", self.sid_name(m.stream_id)),
                    keyval("beg", m.beg),
                    keyval("end", m.end),
                ];
                print("gap", &fields);
            }
            // the C++ driver prints a sync's answer as synced and its refusal
            // as the gateway's error, which names no request; a sync that the
            // end of the write role or of the x2cli library took with it
            // reached no gateway frame
            Event::SyncEnd(m) => match m.why {
                UASyncEndMsg::why_answered => {
                    let fields = [
                        keyval("name", self.sid_name(m.stream_id)),
                        keyval("eof", m.eof),
                    ];
                    print("synced", &fields);
                }
                UASyncEndMsg::why_refused => {
                    print(
                        "error",
                        &[keyval("request", 0), keyval("reason", m.reason.value)],
                    );
                }
                _ => {}
            },
            // one gateway close tells every write holder of the stream, and
            // the C++ driver prints the close once; a preempt prints from the
            // Closed that follows.  A refused write reopen prints the
            // gateway's error under each write holder's request.
            Event::WriteEnd(m) => {
                if m.why == UAWriteEndMsg::why_closed && m.closereason != Closereason::preempted {
                    if last_close != Some(m.stream_id) {
                        let fields = [
                            keyval("name", self.sid_name(m.stream_id)),
                            keyval("reason", m.closereason.value),
                        ];
                        print("closed", &fields);
                    }
                    self.write_close = Some(m.stream_id);
                } else if m.why == UAWriteEndMsg::why_refused {
                    let fields = [
                        keyval("request", app(m.request_id)),
                        keyval("reason", m.reason.value),
                    ];
                    print("error", &fields);
                }
            }
            Event::Closed(m) => {
                let fields = [
                    keyval("name", self.sid_name(m.stream_id)),
                    keyval("reason", m.reason.value),
                ];
                print("closed", &fields);
            }
            Event::Acked(m) => {
                print(
                    "ack",
                    &[keyval("request", app(m.request_id)), keyval("reason", 0)],
                );
            }
            // a publish with an ack carries the app's request id; a rejected
            // sequenced publish carries the default id and names the stream
            // and the seqno
            Event::Rejected(m) => match app(m.request_id) {
                0 => {
                    let fields = [
                        keyval("name", self.sid_name(m.stream_id)),
                        keyval("seq", m.beg),
                        keyval("reason", m.reason.value),
                    ];
                    print("rejected", &fields);
                }
                id => print(
                    "ack",
                    &[keyval("request", id), keyval("reason", m.reason.value)],
                ),
            },
            Event::PubRoom(m) => {
                let room = self
                    .streams
                    .iter()
                    .position(|st| st.sid == m.stream_id && st.room_wait);
                if let Some(i) = room {
                    self.streams[i].room_wait = false;
                    let mut seq = self.streams[i].room_seq;
                    while seq < self.streams[i].source.len() as u64 && !self.streams[i].room_wait {
                        self.send(c, i, seq, "pub");
                        seq += 1;
                    }
                }
            }
            Event::Appmsg(m) => {
                let fields = [
                    keyval(
                        "schema",
                        lib_x2prot::schema_id_text(&m.schema_id.value.value),
                    ),
                    keyval("local_type", m.local_type),
                    keyval("cluster_type", m.cluster_type),
                    keyval("error", String::from_utf8_lossy(m.error)),
                ];
                print("appmsg", &fields);
            }
            Event::GwError(m) => {
                let fields = [
                    keyval("request", app(m.request_id)),
                    keyval("reason", m.reason.value),
                ];
                print("error", &fields);
            }
            // a request the x2cli library does not format is answered by
            // messages it passes through: a command's output and its end
            Event::GwMsg(m) => {
                if let Ok(out) = GUCmdOutputMsg::decode(m.msg) {
                    let logcat = String::from_utf8_lossy(out.logcat).into_owned();
                    let fields = [
                        keyval("request", app(out.request_id)),
                        keyval("logcat", logcat),
                    ];
                    print("cmdout", &fields);
                } else if let Ok(end) = GUEndRequestMsg::decode(m.msg) {
                    let fields = [
                        keyval("request", app(end.request_id)),
                        keyval("retcode", end.retcode),
                    ];
                    print("end", &fields);
                }
            }
            Event::Ended(m) => {
                print("ended", &[keyval("reason", m.reason.value)]);
                self.ended = true;
            }
            Event::Unreachable { .. } => {}
        }
    }
}

/// Reads the command line and runs the loop, with stdin as its input, until
/// stdin ends or the x2cli library ends for good, and returns whether the
/// x2cli library ended.  At the end of stdin the driver leaves, which hangs
/// up.
fn run() -> Result<bool, String> {
    let cmd = x2tool::parse(x2::args().into_iter(), &["gw", "token", "cwd", "in"])?;
    let gw = x2tool::resolve_gw(&cmd.str("gw", ""), "")?;
    let token = cmd.str("token", "");
    let opts = Options {
        gw,
        token: Some(token).filter(|t| !t.is_empty()),
        // a test may wait longer than the gateway's idle drop between two
        // requests, so the x2cli library beats as an app's does
        hb: true,
        conn_max_retry: 6,
        conn_backoff: Duration::ZERO,
        conn_timeout: Some(Duration::from_secs(10)),
        ..Options::default()
    };
    let mut d = Driver {
        cwd: cmd.str("cwd", ""),
        streams: Vec::new(),
        fetched: HashSet::new(),
        fetches: HashMap::new(),
        write_close: None,
        leaving: false,
        ended: false,
    };
    let stdin = Input::lines(
        BufReader::new(io::stdin()),
        |d: &mut Driver, c: &mut Client, line: Vec<u8>| {
            d.request(c, String::from_utf8_lossy(&line).trim());
        },
        |d: &mut Driver, c: &mut Client, _| {
            d.leaving = true;
            let _ = c.leave();
        },
    )
    // a request waits behind a publish that waits for PubRoom
    .gate(|d: &Driver, _: &Client| !d.waiting());
    let ret = x2::run(&opts, &mut d, vec![stdin]);
    // the end the driver printed is the run's whole report
    if !d.ended {
        ret.map_err(|e| e.to_string())?;
    }
    Ok(d.ended)
}

fn main() -> ExitCode {
    match run() {
        Ok(false) => ExitCode::SUCCESS,
        Ok(true) => ExitCode::FAILURE,
        Err(e) => {
            eprintln!("atf_x2cli.error {e:?}");
            ExitCode::FAILURE
        }
    }
}
