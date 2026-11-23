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
// Source: rs/x2/examples/schema.rs
//

//! schema gives a stream's records a schema.  It registers an Avro schema on
//! /sys/schema, publishes fills encoded by it on a stream, and reads the stream
//! back, decoding each record into a `Fill`.  It leaves once every fill it
//! published came back.
//!
//! Usage: cargo run --example schema -- -gw host:port -token t [-stream path]
//!
//! Writing /sys/schema takes a grant that root holds,
//! so -token is root's token; for a local X2,
//! `x2cfg -token -user:root` prints it.
//!
//! An Avro record carries its values and no field names.  Each record names its
//! schema by an id instead: 16 bytes of the SHA-256 of the schema's kind, name and
//! text.  The cluster keeps every schema on /sys/schema under its id, and a
//! reader looks the id up to decode a record.  A producer therefore publishes a
//! record only once the schema it names is committed, and the program goes
//! through four steps, each started by the event that ends the one before:
//!
//!  0. create the stream of fills, which leaves a stream that exists as it is;
//!  1. open /sys/schema, publish the schema keyed by its id, and read the
//!     stream at the cluster's acklevel, which delivers only committed records;
//!  2. once the schema comes back on that read, open the stream of fills, read
//!     it from the start, and publish the fills;
//!  3. print each record the read delivers, and leave once every fill came back.
//!
//! The program computes the id and encodes the Avro itself, since the client
//! library knows nothing of schemas.  Registering the same text again gives the
//! same id and changes nothing.

use std::collections::VecDeque;
use std::process::ExitCode;

use x2::{Admin, AdminEnd, AdminFail, Client, Event, Handler, Options};
use x2gen::Encode;
use x2gen::algo::Uuid;
use x2gen::x2::{
    AvroMsg, FetchFlags, KeyedMsg, Openmode, Refusal, RequestId, SchemaId, SchemaMsg, Schemakind,
    StreamId, UAWriteEndMsg,
};

/// The schema of a Fill, in the compact JSON that x2write registers, so both
/// register the same text under the same id.
const FILL_SCHEMA: &str = r#"{"type":"record","name":"Fill","fields":[{"name":"symbol","type":"string"},{"name":"qty","type":"int"},{"name":"price","type":"double"}]}"#;

/// One trade, the Rust value of a record of FILL_SCHEMA.
struct Fill {
    symbol: String,
    qty: i32,
    price: f64,
}

/// Returns the records the program publishes.
fn fills() -> Vec<Fill> {
    vec![
        Fill {
            symbol: "ACME".into(),
            qty: 100,
            price: 12.5,
        },
        Fill {
            symbol: "ACME".into(),
            qty: 40,
            price: 12.75,
        },
        Fill {
            symbol: "INIT".into(),
            qty: 7,
            price: 101.25,
        },
    ]
}

/// The command line: every option with its value.
struct Args {
    gw: String,
    stream: String,
    token: Option<String>,
}

/// Returns the command line ARGV parsed, or the reason it does not parse.  An
/// option is `-name value`, `--name value` or `-name=value`.
fn parse(argv: impl Iterator<Item = String>) -> Result<Args, String> {
    let mut ret = Args {
        gw: String::new(),
        stream: "/public/fills".into(),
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
            "stream" => ret.stream = value()?,
            "token" => ret.token = Some(value()?).filter(|t| !t.is_empty()),
            _ => return Err(format!("unknown option {name}")),
        }
    }
    Ok(ret)
}

/// Returns the error that ends the program when the x2cli library refused its
/// request VERB with R.
fn refused(verb: &str, r: Refusal) -> String {
    format!(
        "the x2cli library refused the {verb}: {}",
        Refusal::why_print(r.why)
    )
}

/// Returns the id of the Avro schema TEXT, which lib_x2prot::get_schema_id
/// computes: the first 16 bytes of the SHA-256 of the kind's byte, the name, one
/// zero byte and the text.  An Avro schema has an empty name.
fn schema_id(text: &str) -> SchemaId {
    SchemaId {
        value: Uuid {
            value: lib_x2prot::get_schema_id(Schemakind::avsc.value, b"", text.as_bytes()),
        },
    }
}

/// Returns ID as /sys/schema keys it.
fn uuid_text(id: SchemaId) -> String {
    lib_x2prot::schema_id_text(&id.value.value)
}

/// Returns MSG in its wire form.
fn frame(msg: &impl Encode) -> Vec<u8> {
    let mut ret = Vec::new();
    msg.encode_into(&mut ret);
    ret
}

/// Returns the record that registers schema TEXT under ID: a KeyedMsg keyed by
/// the id's text, holding the SchemaMsg.
fn schema_record(id: SchemaId, text: &str) -> Vec<u8> {
    let schema = frame(&SchemaMsg {
        kind: Schemakind::avsc,
        name: b"",
        text: text.as_bytes(),
    });
    let key = uuid_text(id);
    frame(&KeyedMsg {
        key: key.as_bytes(),
        payload: &schema,
        ..KeyedMsg::default()
    })
}

/// Appends V to OUT as Avro writes an int or a long: a zigzag varint.
fn put_varint(out: &mut Vec<u8>, v: i64) {
    let mut u = ((v << 1) ^ (v >> 63)) as u64;
    while u >= 0x80 {
        out.push((u as u8) | 0x80);
        u >>= 7;
    }
    out.push(u as u8);
}

/// Returns the zigzag varint at the head of BUF and the bytes it took, or None
/// when BUF ends inside it.
fn get_varint(buf: &[u8]) -> Option<(i64, usize)> {
    let mut u = 0u64;
    for (i, b) in buf.iter().enumerate().take(10) {
        u |= u64::from(b & 0x7f) << (7 * i);
        if b & 0x80 == 0 {
            return Some((((u >> 1) as i64) ^ -((u & 1) as i64), i + 1));
        }
    }
    None
}

/// Returns the Avro binary encoding of F, field by field in the schema's order:
/// a string is its length and its bytes, an int a zigzag varint, and a double 8
/// bytes little-endian.
fn encode_fill(f: &Fill) -> Vec<u8> {
    let mut b = Vec::new();
    put_varint(&mut b, f.symbol.len() as i64);
    b.extend_from_slice(f.symbol.as_bytes());
    put_varint(&mut b, i64::from(f.qty));
    b.extend_from_slice(&f.price.to_le_bytes());
    b
}

/// Returns the Fill that the Avro body BODY encodes, or why it does not decode.
fn decode_fill(body: &[u8]) -> Result<Fill, &'static str> {
    let (n, k) = get_varint(body).ok_or("symbol runs past the record")?;
    let n = usize::try_from(n).map_err(|_| "symbol has a negative length")?;
    let symbol = body.get(k..k + n).ok_or("symbol runs past the record")?;
    let body = &body[k + n..];
    let (qty, k) = get_varint(body).ok_or("qty runs past the record")?;
    let qty = i32::try_from(qty).map_err(|_| "qty is not an int")?;
    let price: [u8; 8] = body[k..].try_into().map_err(|_| "price is not a double")?;
    Ok(Fill {
        symbol: String::from_utf8_lossy(symbol).into_owned(),
        qty,
        price: f64::from_le_bytes(price),
    })
}

/// The program's state.
#[derive(Default)]
struct Writer {
    stream: String,
    /// The id of FILL_SCHEMA, and the record that registers it.
    id: SchemaId,
    schema_rec: Vec<u8>,
    /// The acklevel the cluster promises, from AuthOk.
    acklevel: u8,
    /// Creates the stream of fills, and the create, made at the first login.
    admin: Admin,
    create: Option<RequestId>,
    /// The open of /sys/schema, its stream, and its read.
    open_schema: Option<RequestId>,
    schema_sid: Option<StreamId>,
    fetch_schema: Option<RequestId>,
    /// The schema came back committed; the fills may go out.
    committed: bool,
    /// The open of the stream of fills, its stream, and its read.
    open: Option<RequestId>,
    sid: Option<StreamId>,
    fetch: Option<RequestId>,
    /// The stream's eof when it first opened: a record below it is history.
    history: u64,
    /// The seqno the next fill takes.
    next: u64,
    /// The fills encoded and not yet published, and the ones published that
    /// have not come back, oldest first.
    unsent: VecDeque<Vec<u8>>,
    pending: VecDeque<Vec<u8>>,
}

impl Writer {
    /// Takes the END of the create of the stream of fills.  A create that a lost
    /// connection ended goes again at the next login, and one that succeeds
    /// opens /sys/schema, which the x2cli library opens again after a lost
    /// connection.
    fn created(&mut self, c: &mut Client, end: AdminEnd) {
        match end.result {
            Err(AdminFail::Lost) => self.create = None,
            Err(e) => c.fail(e),
            Ok(()) => {
                let id = c.request_id();
                self.open_schema = Some(id);
                if let Err(r) = c.open(id, "/sys/schema", Openmode::lane, 0) {
                    c.fail(refused("open", r));
                }
            }
        }
    }

    /// Takes an Opened of /sys/schema at eof EOF on stream SID.  The first one
    /// reads the stream from its eof at the cluster's acklevel, so the read
    /// delivers a record only once the cluster holds it committed.  Until the
    /// schema comes back, every Opened publishes it at the eof, again after a
    /// lost connection: a second copy is the same bytes under the same key, so
    /// it changes nothing.
    fn schema_opened(&mut self, c: &mut Client, sid: StreamId, eof: u64) {
        if self.schema_sid.is_none() {
            self.schema_sid = Some(sid);
            let mut flags = FetchFlags::default();
            flags.set_acklevel(self.acklevel);
            let id = c.request_id();
            self.fetch_schema = Some(id);
            if let Err(r) = c.fetch(id, sid, eof, x2::TAIL, flags) {
                c.fail(refused("fetch", r));
            }
        }
        let published = match self.committed {
            true => Ok(()),
            false => c.publish(sid, eof, &self.schema_rec),
        };
        if let Err(r) = published {
            c.fail(refused("publish", r));
        }
    }

    /// Takes a record DATA of the read of /sys/schema.  The first record equal
    /// to the program's own schema record says the schema is committed, and the
    /// program opens the stream of fills.
    fn schema_commit_maybe(&mut self, c: &mut Client, data: &[u8]) {
        if !self.committed && data == self.schema_rec.as_slice() {
            self.committed = true;
            println!("committed");
            let id = c.request_id();
            self.open = Some(id);
            if let Err(r) = c.open(id, &self.stream, Openmode::lane, 0) {
                c.fail(refused("open", r));
            }
        }
    }

    /// Takes an Opened of the stream of fills at eof EOF on stream SID.  The
    /// first one reads the stream from the start and follows its tail, and
    /// encodes the fills.  Every one publishes what waits, from the eof: a fill
    /// sent before a lost connection may not have landed, so it goes again.
    fn stream_opened(&mut self, c: &mut Client, sid: StreamId, eof: u64) {
        if self.sid.is_none() {
            self.sid = Some(sid);
            self.history = eof;
            let mut flags = FetchFlags::default();
            flags.set_acklevel(1);
            let id = c.request_id();
            self.fetch = Some(id);
            if let Err(r) = c.fetch(id, sid, 0, x2::TAIL, flags) {
                c.fail(refused("fetch", r));
            }
            for f in fills() {
                self.unsent.push_back(frame(&AvroMsg {
                    schema: self.id,
                    data: &encode_fill(&f),
                }));
            }
        }
        self.next = eof;
        while let Some(rec) = self.pending.pop_back() {
            self.unsent.push_front(rec);
        }
        self.publish(c);
    }

    /// Publishes the fills that wait, each at the next seqno.  A refusal leaves
    /// the rest to wait for PubRoom.
    fn publish(&mut self, c: &mut Client) {
        let Some(sid) = self.sid else {
            return;
        };
        while let Some(rec) = self.unsent.front() {
            if c.publish(sid, self.next, rec).is_err() {
                return;
            }
            self.next += 1;
            self.pending.extend(self.unsent.pop_front());
        }
    }

    /// Prints one record DATA of the stream: a Fill when it is an Avro record of
    /// FILL_SCHEMA, and its length otherwise.
    fn print(&self, data: &[u8]) {
        match AvroMsg::decode(data) {
            Ok(msg) if msg.schema == self.id => match decode_fill(msg.data) {
                Ok(f) => println!("fill symbol:{} qty:{} price:{}", f.symbol, f.qty, f.price),
                Err(why) => println!("bad fill: {why}"),
            },
            Ok(msg) => println!("other schema:{}", uuid_text(msg.schema)),
            Err(_) => println!("other len:{}", data.len()),
        }
    }
}

impl Handler for Writer {
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        for end in self.admin.handle(ev) {
            self.created(c, end);
        }
        match ev {
            Event::AuthOk { msg, .. } => {
                self.acklevel = msg.acklevel;
                if self.create.is_none() {
                    let id = c.request_id();
                    self.create = Some(id);
                    if let Err(r) = self.admin.create_stream(c, id, &self.stream) {
                        c.fail(refused("create", r));
                    }
                }
            }
            Event::Opened(m) if Some(m.request_id) == self.open_schema => {
                self.schema_opened(c, m.stream_id, m.eof);
            }
            Event::Opened(m) if Some(m.request_id) == self.open => {
                self.stream_opened(c, m.stream_id, m.eof);
            }
            Event::Records(r) if Some(r.request_id) == self.fetch_schema => {
                let Some(sid) = self.schema_sid else {
                    return;
                };
                for rec in x2::messages(&r, sid) {
                    self.schema_commit_maybe(c, rec.data);
                }
            }
            // each record prints; one past the history that matches the
            // oldest pending fill is the program's own coming back
            Event::Records(r) if Some(r.request_id) == self.fetch => {
                let Some(sid) = self.sid else {
                    return;
                };
                for rec in x2::messages(&r, sid) {
                    self.print(rec.data);
                    if rec.seq >= self.history
                        && self.pending.front().map(Vec::as_slice) == Some(rec.data)
                    {
                        self.pending.pop_front();
                    }
                }
                if self.unsent.is_empty() && self.pending.is_empty() {
                    let _ = c.leave();
                }
            }
            Event::PubRoom(_) => self.publish(c),
            Event::GwError(m) => {
                let text = String::from_utf8_lossy(m.text);
                c.fail(format!("gateway error, reason {}: {text}", m.reason.value));
            }
            Event::WriteEnd(m) => {
                c.fail(format!(
                    "the gateway took a write role: {}",
                    UAWriteEndMsg::why_print(m.why)
                ));
            }
            Event::FetchEnd(m) => {
                c.fail(format!(
                    "the read ended: {}",
                    String::from_utf8_lossy(m.text)
                ));
            }
            _ => {}
        }
    }
}

/// Registers the schema and publishes the fills on ARGS.stream through gateway
/// ARGS.gw as the holder of ARGS.token, until every fill came back.
fn run(args: &Args) -> Result<(), x2::Error> {
    let opts = Options {
        token: args.token.clone(),
        ..Options::new(&args.gw)
    };
    let id = schema_id(FILL_SCHEMA);
    println!("schema {}", uuid_text(id));
    let mut writer = Writer {
        stream: args.stream.clone(),
        id,
        schema_rec: schema_record(id, FILL_SCHEMA),
        ..Writer::default()
    };
    x2::run(&opts, &mut writer, vec![])
}

fn main() -> ExitCode {
    let result =
        parse(std::env::args().skip(1)).and_then(|args| run(&args).map_err(|e| e.to_string()));
    match result {
        Ok(()) => ExitCode::SUCCESS,
        Err(text) => {
            eprintln!("schema: {text}");
            ExitCode::FAILURE
        }
    }
}
