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
// Source: rs/x2/examples/chat.rs
//

//! chat is a chat room on one X2 stream.  It prints the room's history, then
//! follows the room and prints each message as it arrives, while it publishes
//! each line you type as `<name>: <line>`.  When its input ends it waits until
//! every message it sent has come back on the room, so the room it printed ends
//! with its own last message, and exits.
//!
//! Usage: cargo run --example chat -- -gw host:port -name alice [-room path] [-token t]
//!
//! The chat creates the room's stream when it is missing.
//!
//! The program runs on the x2 loop.  Its state is the fields of `Chat`, which
//! only its handler and its input functions touch, one call at a time, on the
//! loop's thread.

use std::collections::VecDeque;
use std::io::{self, BufReader};
use std::process::ExitCode;

use x2::{Admin, AdminEnd, AdminFail, Client, Event, Handler, Input, Options};
use x2gen::x2::{FetchFlags, Openmode, Refusal, RequestId, StreamId, UAWriteEndMsg};

/// The command line: every option with its value.
struct Args {
    gw: String,
    room: String,
    name: String,
    token: Option<String>,
}

/// Returns the command line ARGV parsed, or the reason it does not parse.  An
/// option is `-name value`, `--name value` or `-name=value`.
fn parse(argv: impl Iterator<Item = String>) -> Result<Args, String> {
    let mut ret = Args {
        gw: String::new(),
        room: "/public/chat".into(),
        name: String::new(),
        token: None,
    };
    let mut argv = argv;
    while let Some(arg) = argv.next() {
        let (name, inline) = match arg.split_once('=') {
            Some((n, v)) => (n.to_string(), Some(v.to_string())),
            None => (arg, None),
        };
        let mut value = || {
            inline
                .clone()
                .or_else(|| argv.next())
                .ok_or_else(|| format!("{name} needs a value"))
        };
        match name.trim_start_matches('-') {
            "gw" => ret.gw = value()?,
            "room" => ret.room = value()?,
            "name" => ret.name = value()?,
            "token" => ret.token = Some(value()?).filter(|t| !t.is_empty()),
            _ => return Err(format!("unknown option {name}")),
        }
    }
    if ret.name.is_empty() {
        return Err("-name is required".into());
    }
    Ok(ret)
}

/// Returns the error that ends the chat when the x2cli library refused its
/// request VERB with R.
fn refused(verb: &str, r: Refusal) -> String {
    format!(
        "the x2cli library refused the {verb}: {}",
        Refusal::why_print(r.why)
    )
}

/// DATA, a record's bytes, as a terminal shows it and acts on none of it: a
/// control character other than tab, DEL and a C1 control are written as \xHH,
/// and a byte of no UTF-8 character reads as U+FFFD.
fn shown(data: &[u8]) -> String {
    let mut ret = String::new();
    for c in String::from_utf8_lossy(data).chars() {
        if c != '\t' && (c < ' ' || ('\u{7f}'..'\u{a0}').contains(&c)) {
            ret.push_str(&format!("\\x{:02x}", c as u32));
        } else {
            ret.push(c);
        }
    }
    ret
}

/// The chat's state.
#[derive(Default)]
struct Chat {
    room: String,
    name: String,
    /// Creates the room, and the create, made at the first login.
    admin: Admin,
    create: Option<RequestId>,
    /// The open of the room, made once the create ended, the room's stream once
    /// the open answered, and the read of the room.
    open: Option<RequestId>,
    sid: Option<StreamId>,
    fetch: Option<RequestId>,
    /// The room's eof when it first opened.  A message below it is history,
    /// so it is none of this chat's, even when its text is the same.
    history: u64,
    /// The seqno this chat publishes its next message at.
    next: u64,
    /// The messages not published yet, and the ones published that have not
    /// come back on the room, each in the order typed.
    unsent: VecDeque<Vec<u8>>,
    pending: VecDeque<Vec<u8>>,
    /// The input ended.
    done: bool,
}

impl Chat {
    /// Publishes the unsent messages in order, each at the next seqno, until
    /// the x2cli library refuses one: no room in pubcredit, which PubRoom
    /// ends, or a room that is not open, which the next Opened ends.
    fn publish(&mut self, c: &mut Client) {
        let Some(sid) = self.sid else {
            return;
        };
        while let Some(text) = self.unsent.front() {
            if c.publish(sid, self.next, &x2::raw_record(text)).is_err() {
                return;
            }
            self.next += 1;
            self.pending.extend(self.unsent.pop_front());
        }
    }

    /// Leaves once the input ended and every message this chat sent came
    /// back on the room.
    fn leave_maybe(&mut self, c: &mut Client) {
        if self.done && self.unsent.is_empty() && self.pending.is_empty() {
            let _ = c.leave();
        }
    }

    /// Takes a line of the input: it becomes the message `<name>: <line>`,
    /// which goes out when the room takes it.
    fn line(&mut self, c: &mut Client, line: Vec<u8>) {
        let line = line.strip_suffix(b"\r").unwrap_or(&line);
        if line.is_empty() {
            return;
        }
        let mut text = format!("{}: ", self.name).into_bytes();
        text.extend_from_slice(line);
        self.unsent.push_back(text);
        self.publish(c);
    }

    /// Takes the end of the room's create.  The x2cli library opens the room
    /// again after a lost connection, so the chat opens it once.  A create that
    /// a lost connection ended goes again at the next login.
    fn created(&mut self, c: &mut Client, end: AdminEnd) {
        match end.result {
            Err(AdminFail::Lost) => self.create = None,
            Err(e) => c.fail(e),
            Ok(()) => {
                let id = c.request_id();
                self.open = Some(id);
                if let Err(r) = c.open(id, &self.room, Openmode::lane, 0) {
                    c.fail(refused("open", r));
                }
            }
        }
    }

    /// Takes the end of the input, or the error that ended it.
    fn input_end(&mut self, c: &mut Client, err: Option<io::Error>) {
        if let Some(e) = err {
            c.fail(e);
            return;
        }
        self.done = true;
        self.leave_maybe(c);
    }
}

impl Handler for Chat {
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        for end in self.admin.handle(ev) {
            self.created(c, end);
        }
        match ev {
            // a create leaves a room that exists as it is, so every member
            // creates the room it joins, and opens it when the create ends
            Event::AuthOk { .. } if self.create.is_none() => {
                let id = c.request_id();
                self.create = Some(id);
                if let Err(r) = self.admin.create_stream(c, id, &self.room) {
                    c.fail(refused("create", r));
                }
            }
            // the first answer marks the end of the history and starts the
            // read of the room from its first message on; every answer, the
            // reopens included, says where this chat publishes next, so the
            // messages that did not come back go out again from there.  A
            // message that landed before the loss then shows twice.
            Event::Opened(m) if Some(m.request_id) == self.open => {
                if self.sid.is_none() {
                    self.sid = Some(m.stream_id);
                    self.history = m.eof;
                    let mut flags = FetchFlags::default();
                    flags.set_acklevel(1);
                    let id = c.request_id();
                    self.fetch = Some(id);
                    if let Err(r) = c.fetch(id, m.stream_id, 0, x2::TAIL, flags) {
                        c.fail(refused("fetch", r));
                    }
                }
                self.next = m.eof;
                while let Some(text) = self.pending.pop_back() {
                    self.unsent.push_front(text);
                }
                self.publish(c);
            }
            Event::OpenEnd(m) if Some(m.request_id) == self.open && self.sid.is_none() => {
                c.fail(format!("no stream matches {}", self.room));
            }
            Event::PubRoom(_) => self.publish(c),
            // each message prints; one past the history that matches the
            // oldest message this chat sent is that message coming back
            Event::Records(r) => {
                let Some(sid) = self.sid else {
                    return;
                };
                for rec in x2::messages(&r, sid) {
                    println!("{}", shown(rec.data));
                    if rec.seq >= self.history
                        && self.pending.front().map(Vec::as_slice) == Some(rec.data)
                    {
                        self.pending.pop_front();
                    }
                }
                self.leave_maybe(c);
            }
            Event::GwError(m)
                if Some(m.request_id) == self.open || Some(m.request_id) == self.fetch =>
            {
                let text = String::from_utf8_lossy(m.text);
                c.fail(format!("gateway error, reason {}: {text}", m.reason.value));
            }
            Event::WriteEnd(m) => {
                c.fail(format!(
                    "the room took this chat's writer away: {}",
                    UAWriteEndMsg::why_print(m.why)
                ));
            }
            _ => {}
        }
    }
}

/// Joins ARGS.room through gateway ARGS.gw as the holder of ARGS.token, with
/// standard input as the chat's input, until the input ends and every
/// message sent came back.
fn run(args: &Args) -> Result<(), x2::Error> {
    let opts = Options {
        token: args.token.clone(),
        ..Options::new(&args.gw)
    };
    let mut chat = Chat {
        room: args.room.clone(),
        name: args.name.clone(),
        ..Chat::default()
    };
    let stdin = Input::lines(BufReader::new(io::stdin()), Chat::line, Chat::input_end);
    x2::run(&opts, &mut chat, vec![stdin])
}

fn main() -> ExitCode {
    let result =
        parse(std::env::args().skip(1)).and_then(|args| run(&args).map_err(|e| e.to_string()));
    match result {
        Ok(()) => ExitCode::SUCCESS,
        Err(text) => {
            eprintln!("chat: {text}");
            ExitCode::FAILURE
        }
    }
}
