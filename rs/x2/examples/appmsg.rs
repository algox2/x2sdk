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
// Source: rs/x2/examples/appmsg.rs
//

//! Publishes an app's own openacr messages, the orders of
//! ams.SampMengNewOrderReqMsg, and reads their fields back by the message's
//! layout.
//!
//! The app numbers the message 2004, a number X2 or another app may use too, so
//! it registers the layout, and the cluster gives the layout a type number of
//! its own, from 0x80000000 up.  The client sends each order under that number
//! and hands the app each record under 2004 again.  The example also declares
//! an index over the user field, as <schemaid>/user.
//!
//! ```text
//! cargo run --example appmsg -- -gw host:port [-stream path] [-token t]
//! ```
//!
//! It creates the stream when it is missing, stores and registers the layout,
//! declares the index, publishes three orders, reads them back, prints each
//! order's user, qty and symbol, and exits.  The index is declared on a stream
//! that holds no record yet, so run it against a fresh stream.

use std::process::ExitCode;

use x2::{Admin, Client, Event, Handler, LayoutStore, Options, Schema};
use x2gen::Encode;
use x2gen::Rightpad;
use x2gen::algo::RnullStr8;
use x2gen::ams::{I64Price8, SampMengNewOrderReqMsg, SampMengSymbol};
use x2gen::lib_x2cli::Fieldkind;
use x2gen::x2::{FetchFlags, Openmode, RequestId, StreamId, UASyncEndMsg};

/// Returns the frame of one order.
fn order(qty: i32, price: i64, symbol: &str, user: u32, ioc: bool) -> Vec<u8> {
    let mut buf = Vec::new();
    SampMengNewOrderReqMsg {
        ioc,
        qty,
        price: I64Price8 { value: price },
        symbol: SampMengSymbol {
            symbol: RnullStr8 {
                ch: Rightpad::new(symbol.as_bytes()),
            },
        },
        user,
    }
    .encode_into(&mut buf);
    buf
}

/// The example's state.  The layout store and the schema loader take their
/// events first, and hand on the rest.
struct App {
    stream: String,
    admin: Admin,
    layout: LayoutStore,
    schema: Schema,
    orders: Vec<u8>,
    norder: u64,
    create: Option<RequestId>,
    index: Option<RequestId>,
    open: Option<RequestId>,
    fetch: Option<RequestId>,
    indexed: bool,
    sid: Option<StreamId>,
    eof: u64,
}

impl Handler for App {
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        for e1 in self.layout.handle(c, &ev) {
            let mut schema = std::mem::take(&mut self.schema);
            let held = schema.handle(c, &e1.event());
            self.schema = schema;
            for e2 in held {
                self.take(c, e2.event());
            }
        }
    }
}

impl App {
    /// Acts on one event of the client.
    fn take(&mut self, c: &mut Client, ev: Event<'_>) {
        for end in self.admin.handle(ev) {
            match end.result {
                Err(e) => c.fail(e.to_string()),
                Ok(()) if Some(end.request_id) == self.create => {
                    let id = c.request_id();
                    self.open = Some(id);
                    let _ = c.open(id, self.stream.as_bytes(), Openmode::append, 0);
                }
                Ok(()) if Some(end.request_id) == self.index => {
                    self.indexed = true;
                    self.publish(c);
                }
                Ok(()) => {}
            }
        }
        match ev {
            Event::AuthOk { .. } if self.create.is_none() => {
                let id = c.request_id();
                self.create = Some(id);
                let _ = self.admin.create_stream(c, id, &self.stream);
            }
            Event::Appmsg(m) => {
                if m.cluster_type == 0 {
                    c.fail(format!(
                        "the cluster gave the layout no type number: {}",
                        String::from_utf8_lossy(m.error)
                    ));
                    return;
                }
                let schema = lib_x2prot::schema_id_text(&m.schema_id.value.value);
                println!(
                    "layout {schema} type {} is cluster type {}",
                    m.local_type, m.cluster_type
                );
                // a keyed index is declared on a stream that holds no record
                // yet, so the orders wait for the declaration to end
                let id = c.request_id();
                self.index = Some(id);
                let field = format!("{schema}/user");
                let _ =
                    self.admin
                        .create_index(c, id, &format!("{}:byuser", self.stream), &[&field]);
            }
            Event::Opened(m)
                if Some(m.request_id) == self.open && m.write && self.sid.is_none() =>
            {
                self.sid = Some(m.stream_id);
                self.eof = m.eof;
                self.publish(c);
            }
            Event::SyncEnd(m) if m.why == UASyncEndMsg::why_answered && self.fetch.is_none() => {
                let id = c.request_id();
                self.fetch = Some(id);
                let mut flags = FetchFlags::default();
                flags.set_acklevel(1);
                let _ = c.fetch(id, m.stream_id, self.eof, self.eof + self.norder, flags);
            }
            Event::Records(r) => {
                let Some(sid) = self.sid else {
                    return;
                };
                for rec in x2::messages(&r, sid) {
                    let user = self.schema.field(c, rec.payload, "user", Fieldkind::int_);
                    let qty = self.schema.field(c, rec.payload, "qty", Fieldkind::int_);
                    let sym = self
                        .schema
                        .field(c, rec.payload, "symbol", Fieldkind::string);
                    // the record reaches the app under its own number, and the
                    // cluster keeps it under the layout's
                    let typ = u32::from_le_bytes([
                        rec.payload[0],
                        rec.payload[1],
                        rec.payload[2],
                        rec.payload[3],
                    ]);
                    println!(
                        "order type {typ} cluster type {} user {} qty {} symbol {}",
                        c.appmsg_cluster_type(rec.payload),
                        user.i,
                        qty.i,
                        sym.str
                    );
                }
            }
            Event::FetchEnd(_) => {
                let _ = c.leave();
            }
            Event::GwError(m) => c.fail(format!(
                "the gateway refused: {}",
                String::from_utf8_lossy(m.text)
            )),
            _ => {}
        }
    }

    /// Publishes the orders once the stream is open and the index is declared,
    /// and syncs.  Each order goes out under its own type number, 2004, and the
    /// client sends it under the cluster's.
    fn publish(&mut self, c: &mut Client) {
        let Some(sid) = self.sid.filter(|_| self.indexed) else {
            return;
        };
        if let Err(r) = c.publish(sid, self.eof, &self.orders) {
            c.fail(format!("the publish was refused, why {}", r.why));
            return;
        }
        let _ = c.sync(sid);
    }
}

/// Runs the example with the command line ARGV.
fn run(argv: Vec<String>) -> Result<(), String> {
    let (mut gw, mut stream, mut token) = (String::new(), "/public/orders".to_string(), None);
    let mut it = argv.into_iter();
    while let Some(arg) = it.next() {
        let mut value = || it.next().ok_or(format!("{arg} needs a value"));
        match arg.trim_start_matches('-') {
            "gw" => gw = value()?,
            "stream" => stream = value()?,
            "token" => token = Some(value()?).filter(|t| !t.is_empty()),
            other => return Err(format!("unknown option {other}")),
        }
    }
    let mut orders = order(100, 1250000000, "ACME", 7, false);
    orders.extend(order(-40, 1275000000, "ACME", 9, false));
    orders.extend(order(5, 10125000000, "INIT", 7, true));
    let mut app = App {
        stream,
        admin: Admin::new(),
        layout: LayoutStore::new(&[SampMengNewOrderReqMsg::OPENACR])?,
        schema: Schema::new(),
        orders,
        norder: 3,
        create: None,
        index: None,
        open: None,
        fetch: None,
        indexed: false,
        sid: None,
        eof: 0,
    };
    let opts = Options {
        token,
        ..Options::new(&gw)
    };
    x2::run(&opts, &mut app, Vec::new()).map_err(|e| e.to_string())
}

fn main() -> ExitCode {
    match run(std::env::args().skip(1).collect()) {
        Ok(()) => ExitCode::SUCCESS,
        Err(text) => {
            eprintln!("appmsg: {text}");
            ExitCode::FAILURE
        }
    }
}
