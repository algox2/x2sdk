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
// Source: rs/x2/tests/schema.rs
//

//! The schema loader against a scripted gateway: each test runs an app on
//! `x2::run` that hands every event to a Schema, reads the stream /s with a
//! fetch or a key query, and reads fields of the app messages that reach it.
//! The gateway keeps /sys/schema as keys that its key queries find.  Each test
//! checks what reached the app, in what order, and which key queries the
//! gateway had read by then.  The expected field values are the ones the C++
//! x2read prints in the comptest atf_x2cli.AppmsgField.

mod gateway;

use std::sync::mpsc;
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::Duration;

use gateway::{Gateway, Store};
use x2::{Client, Event, Handler, LayoutStore, Options, Schema, fieldval_text};
use x2gen::Encode;
use x2gen::lib_x2cli::Fieldkind;
use x2gen::x2::*;

/// The cluster's type number of the order layout on this gateway.
const CLUSTER: u32 = 0x8000_0005;

/// The key /sys/schema keeps the record of CLUSTER under.
const APPMSG_KEY: &str = "appmsg/2147483653";

/// The canonical text of the layout of ams.SampMengNewOrderReqMsg.
const ORDER: &str = x2gen::ams::SampMengNewOrderReqMsg::OPENACR;

/// The id the C++ x2write printed for the order layout.
const ORDER_ID: &str = "88a362a7-18a1-d740-702f-3a23d1de1f8c";

/// The fields the app reads of each message, the last one in no layout.
const PATHS: [&str; 6] = ["qty", "price", "symbol", "ioc", "user", "side"];

/// Returns the frames of BUF, back to back.
fn frames(buf: &[u8]) -> Vec<&[u8]> {
    let mut ret = Vec::new();
    let mut pos = 0;
    while pos + 8 <= buf.len() {
        let n = u32::from_le_bytes([buf[pos + 4], buf[pos + 5], buf[pos + 6], buf[pos + 7]]);
        ret.push(&buf[pos..pos + n as usize]);
        pos += n as usize;
    }
    ret
}

/// Returns the wire form of MSG.
fn enc<M: Encode>(msg: &M) -> Vec<u8> {
    let mut ret = Vec::new();
    msg.encode_into(&mut ret);
    ret
}

/// Returns an order under CLUSTER, laid out as ORDER lays it out.
fn order(ioc: bool, qty: i32, price: i64, symbol: &str, user: u32) -> Vec<u8> {
    let mut ret = CLUSTER.to_le_bytes().to_vec();
    ret.extend_from_slice(&33u32.to_le_bytes());
    ret.push(u8::from(ioc));
    ret.extend_from_slice(&qty.to_le_bytes());
    ret.extend_from_slice(&price.to_le_bytes());
    let mut sym = symbol.as_bytes().to_vec();
    sym.resize(8, 0);
    ret.extend_from_slice(&sym);
    ret.extend_from_slice(&user.to_le_bytes());
    ret
}

/// Returns the first order the comptest writes.
fn order_a() -> Vec<u8> {
    order(true, -5, 1_234_567_890_123, "AB", 9)
}

/// Returns the second order the comptest writes.
fn order_b() -> Vec<u8> {
    order(false, 2, 0, "CD", 0)
}

/// Returns the keyed SsimMsg of the x2db.appmsg row that gives the layout ID
/// the type number TYP, filed under KEY.
fn appmsg_rec(key: &str, id: &str, typ: &str) -> Vec<u8> {
    let row = format!("x2db.appmsg  appmsg:{id}  type:{typ}");
    enc(&KeyedMsg {
        key: key.as_bytes(),
        payload: &enc(&SsimMsg {
            data: row.as_bytes(),
            ..Default::default()
        }),
        ..Default::default()
    })
}

/// Returns the keyed SchemaMsg of the openacr layout TEXT, filed under ID.
fn layout_rec(id: &str, text: &str) -> Vec<u8> {
    enc(&KeyedMsg {
        key: id.as_bytes(),
        payload: &enc(&SchemaMsg {
            kind: Schemakind::openacr,
            name: b"ams.SampMengNewOrderReqMsg",
            text: text.as_bytes(),
        }),
        ..Default::default()
    })
}

/// Files on GW the record of CLUSTER and the order layout it names, as
/// /sys/schema keeps them.
fn file_order(gw: &Gateway) {
    file_order_in(&mut gw.store.lock().unwrap());
}

/// Files in ST the record of CLUSTER and the order layout it names.
fn file_order_in(st: &mut Store) {
    st.keys.push((
        APPMSG_KEY.into(),
        appmsg_rec(APPMSG_KEY, ORDER_ID, "2147483653"),
    ));
    st.keys.push((ORDER_ID.into(), layout_rec(ORDER_ID, ORDER)));
}

/// Makes the stream /s of GW hold RECS, and keeps /sys/schema a stream of its
/// own.
fn hold(gw: &Gateway, recs: Vec<Vec<u8>>) {
    let mut st = gw.store.lock().unwrap();
    st.recs = recs;
    st.more.push(("/sys/schema".into(), Vec::new()));
}

/// Returns the keys of the key queries GW read.
fn queries(gw: &Gateway) -> Vec<String> {
    let st = gw.store.lock().unwrap();
    st.queries.iter().map(|q| q.1.clone()).collect()
}

/// Returns the Fieldval line that a field absent for the reason WHY reads as.
fn absent(why: &str) -> String {
    format!("lib_x2cli.Fieldval  kind:any  absent:{why}  i:0  d:0  str:\"\"")
}

/// Returns the Fieldval line of the int I.
fn int(i: i64) -> String {
    format!("lib_x2cli.Fieldval  kind:int  absent:none  i:{i}  d:0  str:\"\"")
}

/// Returns the Fieldval line of the bool B.
fn boolean(b: bool) -> String {
    format!(
        "lib_x2cli.Fieldval  kind:bool  absent:none  i:{}  d:0  str:\"\"",
        u8::from(b)
    )
}

/// Returns the Fieldval line of the string S.
fn string(s: &str) -> String {
    format!("lib_x2cli.Fieldval  kind:string  absent:none  i:0  d:0  str:{s}")
}

/// Returns the fields of order_a() as the C++ x2read reads them.
fn fields_a() -> Vec<String> {
    vec![
        int(-5),
        int(1_234_567_890_123),
        string("AB"),
        boolean(true),
        int(9),
        absent("missing"),
    ]
}

/// Returns the fields of order_b() as the C++ x2read reads them.
fn fields_b() -> Vec<String> {
    vec![
        int(2),
        int(0),
        string("CD"),
        boolean(false),
        int(0),
        absent("missing"),
    ]
}

/// Returns the fields of an order whose layout the loader holds none of.
fn fields_unparsed() -> Vec<String> {
    vec![absent("unparsed"); 6]
}

/// How the app reads /s.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Mode {
    /// A fetch of every record /s holds.
    Fetch,
    /// A key query of the key "k".
    Query,
    /// Three fetches of every record /s holds: the second once the record of
    /// CLUSTER and its layout are filed, and the third a second and more
    /// after the second ends.
    Reask,
}

/// One event that reached the app: what it was, the fields of each message
/// it carried, and how many key queries the gateway had read by then.
#[derive(Debug, Clone, PartialEq, Eq)]
struct Seen {
    what: &'static str,
    fields: Vec<Vec<String>>,
    nquery: usize,
}

/// An app that hands every event to its Schema, reads /s the way MODE says,
/// and leaves once the read ends.
struct App {
    schema: Schema,
    store: Arc<Mutex<Store>>,
    mode: Mode,
    open: Option<RequestId>,
    read: Option<RequestId>,
    /// The stream /s and its eof, once the open answers.
    stream: Option<(StreamId, u64)>,
    nfetch: usize,
    seen: Vec<Seen>,
}

impl App {
    /// Notes that WHAT reached the app, carrying messages MSGS.
    fn saw(&mut self, c: &Client, what: &'static str, msgs: &[&[u8]]) {
        let fields = msgs
            .iter()
            .map(|m| {
                PATHS
                    .iter()
                    .map(|p| fieldval_text(&self.schema.field(c, m, p, Fieldkind::any)))
                    .collect()
            })
            .collect();
        let nquery = self.store.lock().unwrap().queries.len();
        self.seen.push(Seen {
            what,
            fields,
            nquery,
        });
    }

    /// Takes EV, an event the Schema handed on.
    fn take(&mut self, c: &mut Client, ev: Event<'_>) {
        match ev {
            Event::AuthOk { .. } if self.open.is_none() => {
                let id = c.request_id();
                self.open = Some(id);
                c.open(id, "/s", Openmode::read, 0).unwrap();
            }
            Event::Opened(m) if self.read.is_none() && Some(m.request_id) == self.open => {
                let id = c.request_id();
                self.read = Some(id);
                self.stream = Some((m.stream_id, m.eof));
                match self.mode {
                    Mode::Fetch | Mode::Reask => {
                        self.nfetch += 1;
                        c.fetch(id, m.stream_id, 0, m.eof, FetchFlags::default())
                            .unwrap();
                    }
                    Mode::Query => {
                        let key = enc(&Key { key: b"k" });
                        let query = enc(&UGQueryKeyMsg {
                            request_id: id,
                            stream_id: m.stream_id,
                            key: &key,
                        });
                        c.send(&query).unwrap();
                    }
                }
            }
            Event::Records(m) => {
                let txn = Txnmsg::decode(m.txnmsg).unwrap();
                self.saw(c, "records", &frames(txn.payload));
            }
            Event::FetchEnd(m) if Some(m.request_id) == self.read => {
                self.saw(c, "fetch end", &[]);
                if self.mode == Mode::Reask && self.nfetch < 3 {
                    if self.nfetch == 1 {
                        file_order_in(&mut self.store.lock().unwrap());
                    } else {
                        thread::sleep(Duration::from_millis(1100));
                    }
                    let (sid, eof) = self.stream.unwrap();
                    let id = c.request_id();
                    self.read = Some(id);
                    self.nfetch += 1;
                    c.fetch(id, sid, 0, eof, FetchFlags::default()).unwrap();
                } else {
                    let _ = c.leave();
                }
            }
            Event::GwMsg(m) => {
                if let Ok(answer) = GUQueryRecMsg::decode(m.msg) {
                    let mut msgs = Vec::new();
                    for rec in frames(answer.rec) {
                        msgs.extend(frames(Txnmsg::decode(rec).unwrap().payload));
                    }
                    self.saw(c, "answer", &msgs);
                } else if let Ok(end) = GUEndRequestMsg::decode(m.msg)
                    && Some(end.request_id) == self.read
                {
                    self.saw(c, "query end", &[]);
                    let _ = c.leave();
                }
            }
            _ => {}
        }
    }
}

impl Handler for App {
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        for held in self.schema.handle(c, &ev) {
            self.take(c, held.event());
        }
    }
}

/// Runs an App that reads /s of GW the way MODE says, and returns what
/// reached it.  A run that does not end within twenty seconds fails the test.
fn run(gw: &Gateway, mode: Mode) -> Vec<Seen> {
    let opts = Options {
        conn_backoff: Duration::ZERO,
        ..Options::new(&gw.addr)
    };
    let store = gw.store.clone();
    let (tx, rx) = mpsc::channel();
    thread::spawn(move || {
        let mut app = App {
            schema: Schema::new(),
            store,
            mode,
            open: None,
            read: None,
            stream: None,
            nfetch: 0,
            seen: Vec::new(),
        };
        x2::run(&opts, &mut app, vec![]).unwrap();
        let _ = tx.send(app.seen);
    });
    rx.recv_timeout(Duration::from_secs(20))
        .expect("the run ended")
}

/// Returns the Seen of WHAT with FIELDS, once NQUERY key queries were read.
fn seen(what: &'static str, fields: Vec<Vec<String>>, nquery: usize) -> Seen {
    Seen {
        what,
        fields,
        nquery,
    }
}

// Fetch records of an app message whose layout the loader has not met, and
// check that they wait for the record of its type number and for its layout,
// and then reach the app in order with its fields:
// 1. File the record of CLUSTER and the order layout on /sys/schema.
// 2. Make /s hold two orders, one record of both, and then a raw record.
// 3. Fetch /s.
// 4. Check that the gateway read the key query of appmsg/2147483653 and then
//    the one of the layout's id.
// 5. Check that the app got the record of the orders, then the raw record,
//    then the fetch's end, each after both key queries.
// 6. Check that the orders read the fields the C++ x2read reads.
#[test]
fn a_fetch_waits_for_its_layout_and_keeps_its_order() {
    let gw = Gateway::start();
    file_order(&gw);
    hold(&gw, vec![order_a(), order_b(), x2::raw_record(b"tail")]);
    let got = run(&gw, Mode::Fetch);
    assert_eq!(queries(&gw), [APPMSG_KEY, ORDER_ID]);
    let raw = vec![absent("missing"); 6];
    assert_eq!(
        got,
        [
            seen("records", vec![fields_a(), fields_b()], 2),
            seen("records", vec![raw], 2),
            seen("fetch end", vec![], 2),
        ]
    );
}

// Answer the app's key query with an app message whose layout the loader has
// not met, and check that the query's end waits behind the answer:
// 1. File the record of CLUSTER and the order layout on /sys/schema, and the
//    first order under the key k.
// 2. Ask /s for the key k.
// 3. Check that the gateway read the app's query, then the key query of
//    appmsg/2147483653, then the one of the layout's id.
// 4. Check that the app got the answer and then the query's end, each after
//    all three queries, and that the answer reads the order's fields.
#[test]
fn a_query_end_waits_behind_its_answer() {
    let gw = Gateway::start();
    file_order(&gw);
    hold(&gw, Vec::new());
    gw.store.lock().unwrap().keys.push(("k".into(), order_a()));
    let got = run(&gw, Mode::Query);
    assert_eq!(queries(&gw), ["k", APPMSG_KEY, ORDER_ID]);
    assert_eq!(
        got,
        [
            seen("answer", vec![fields_a()], 3),
            seen("query end", vec![], 3),
        ]
    );
}

// Lose the connection while the loader's key query is out, and check that the
// loader asks again once /sys/schema opens on the next connection:
// 1. File the record of CLUSTER and the order layout, and make the gateway cut
//    the connection at the first key query, unanswered.
// 2. Make /s hold two orders, and fetch them.
// 3. Check that the gateway read the key query of appmsg/2147483653 on the
//    first connection, and again on the second, and the layout's on the
//    second.
// 4. Check that the app got the orders with their fields, and then the
//    fetch's end.
#[test]
fn a_lost_connection_asks_again() {
    let gw = Gateway::start();
    file_order(&gw);
    hold(&gw, vec![order_a(), order_b()]);
    gw.store.lock().unwrap().cut_query = true;
    let got = run(&gw, Mode::Fetch);
    assert_eq!(
        gw.store.lock().unwrap().queries,
        [
            (1, APPMSG_KEY.to_string()),
            (2, APPMSG_KEY.to_string()),
            (2, ORDER_ID.to_string()),
        ]
    );
    assert_eq!(
        got,
        [
            seen("records", vec![fields_a(), fields_b()], 3),
            seen("fetch end", vec![], 3),
        ]
    );
}

// Refuse the loader's open of /sys/schema, and check that the records of an
// app message reach the app at once with every field unparsed:
// 1. File the record of CLUSTER and the order layout, and make the gateway
//    refuse an open of /sys/schema.
// 2. Make /s hold two orders, and fetch them.
// 3. Check that the gateway read no key query.
// 4. Check that the app got the orders with every field unparsed, and then the
//    fetch's end.
#[test]
fn a_refused_schema_open_reads_unparsed() {
    let gw = Gateway::start();
    file_order(&gw);
    hold(&gw, vec![order_a(), order_b()]);
    gw.store.lock().unwrap().refuse.push("/sys/schema".into());
    let got = run(&gw, Mode::Fetch);
    assert!(queries(&gw).is_empty());
    assert_eq!(
        got,
        [
            seen("records", vec![fields_unparsed(), fields_unparsed()], 0),
            seen("fetch end", vec![], 0),
        ]
    );
}

// File the order layout under an id that is not the hash of its text, and
// check that the layout settles unknown, so the records reach the app with
// every field unparsed:
// 1. File the record of CLUSTER, and under its id a layout text with a changed
//    comment.
// 2. Make /s hold two orders, and fetch them.
// 3. Check that the gateway read the key query of appmsg/2147483653 and the
//    layout's.
// 4. Check that the app got the orders with every field unparsed, and then the
//    fetch's end.
#[test]
fn a_layout_under_a_bad_id_settles_unknown() {
    let gw = Gateway::start();
    let text = ORDER.replacen("comment:\"\"", "comment:x", 1);
    {
        let mut st = gw.store.lock().unwrap();
        st.keys.push((
            APPMSG_KEY.into(),
            appmsg_rec(APPMSG_KEY, ORDER_ID, "2147483653"),
        ));
        st.keys.push((ORDER_ID.into(), layout_rec(ORDER_ID, &text)));
    }
    hold(&gw, vec![order_a(), order_b()]);
    let got = run(&gw, Mode::Fetch);
    assert_eq!(queries(&gw), [APPMSG_KEY, ORDER_ID]);
    assert_eq!(
        got,
        [
            seen("records", vec![fields_unparsed(), fields_unparsed()], 2),
            seen("fetch end", vec![], 2),
        ]
    );
}

// File under appmsg/2147483653 a row of another type number, and check that
// the number settles unknown with no ask for a layout:
// 1. File under appmsg/2147483653 the x2db.appmsg row of 2147483654, and the
//    order layout.
// 2. Make /s hold two orders, and fetch them.
// 3. Check that the gateway read the key query of appmsg/2147483653 alone.
// 4. Check that the app got the orders with every field unparsed, and then the
//    fetch's end.
#[test]
fn a_record_of_another_number_settles_unknown() {
    let gw = Gateway::start();
    {
        let mut st = gw.store.lock().unwrap();
        st.keys.push((
            APPMSG_KEY.into(),
            appmsg_rec(APPMSG_KEY, ORDER_ID, "2147483654"),
        ));
        st.keys.push((ORDER_ID.into(), layout_rec(ORDER_ID, ORDER)));
    }
    hold(&gw, vec![order_a(), order_b()]);
    let got = run(&gw, Mode::Fetch);
    assert_eq!(queries(&gw), [APPMSG_KEY]);
    assert_eq!(
        got,
        [
            seen("records", vec![fields_unparsed(), fields_unparsed()], 1),
            seen("fetch end", vec![], 1),
        ]
    );
}

// Leave appmsg/2147483653 off /sys/schema, and check that the end of its key
// query, which comes with no record, settles the number unknown:
// 1. Make /s hold two orders, and fetch them, with /sys/schema empty.
// 2. Check that the gateway read the key query of appmsg/2147483653 alone.
// 3. Check that the app got the orders with every field unparsed, and then the
//    fetch's end.
#[test]
fn a_number_with_no_record_settles_unknown() {
    let gw = Gateway::start();
    hold(&gw, vec![order_a(), order_b()]);
    let got = run(&gw, Mode::Fetch);
    assert_eq!(queries(&gw), [APPMSG_KEY]);
    assert_eq!(
        got,
        [
            seen("records", vec![fields_unparsed(), fields_unparsed()], 1),
            seen("fetch end", vec![], 1),
        ]
    );
}

// Read the fields of orders, one of them cut short, and check each value
// against what lib_x2cli reads, and that a field past the message's end reads
// as unparsed:
// 1. File the record of CLUSTER and the order layout.
// 2. Make /s hold the two orders of the comptest, and an order cut to 20
//    bytes that holds ioc and qty whole and price in part.
// 3. Fetch /s.
// 4. Check that the two orders read the values the C++ x2read prints.
// 5. Check that the cut order reads qty and ioc, that price, symbol and user
//    read as unparsed, and that side reads as missing.
#[test]
fn a_field_past_the_message_end_reads_unparsed() {
    let gw = Gateway::start();
    file_order(&gw);
    let mut cut = order(true, 7, 1, "EF", 3);
    cut.truncate(20);
    cut[4..8].copy_from_slice(&20u32.to_le_bytes());
    hold(&gw, vec![order_a(), order_b(), cut]);
    let got = run(&gw, Mode::Fetch);
    let fields_cut = vec![
        int(7),
        absent("unparsed"),
        absent("unparsed"),
        boolean(true),
        absent("unparsed"),
        absent("missing"),
    ];
    assert_eq!(
        got,
        [
            seen("records", vec![fields_a(), fields_b()], 2),
            seen("records", vec![fields_cut], 2),
            seen("fetch end", vec![], 2),
        ]
    );
}

// Meet a type number whose record /sys/schema does not hold yet, file the
// record, and check that a record within the second reads unparsed and one a
// second later asks again and reads its fields:
// 1. Make /s hold two orders, with /sys/schema empty, and fetch them.
// 2. Check that the gateway read the key query of appmsg/2147483653, and that
//    the orders read unparsed.
// 3. File the record of CLUSTER and the order layout, and fetch /s again at
//    once; check that the gateway read no new key query, and that the orders
//    read unparsed.
// 4. Wait more than a second, and fetch /s again; check that the gateway read
//    the key query of appmsg/2147483653 again and then the layout's, and that
//    the orders read the fields the C++ x2read reads.
#[test]
fn a_number_unknown_for_a_second_is_asked_again() {
    let gw = Gateway::start();
    hold(&gw, vec![order_a(), order_b()]);
    let got = run(&gw, Mode::Reask);
    assert_eq!(queries(&gw), [APPMSG_KEY, APPMSG_KEY, ORDER_ID]);
    assert_eq!(
        got,
        [
            seen("records", vec![fields_unparsed(), fields_unparsed()], 1),
            seen("fetch end", vec![], 1),
            seen("records", vec![fields_unparsed(), fields_unparsed()], 1),
            seen("fetch end", vec![], 1),
            seen("records", vec![fields_a(), fields_b()], 3),
            seen("fetch end", vec![], 3),
        ]
    );
}

/// An app that hands every event to its LayoutStore, notes the store's events
/// and the eof reports that reach it, and leaves at the first Appmsg.  With
/// WATCH set, its login adds an eof watch of /sys/schema of its own at the
/// cluster's acklevel.
struct StoreApp {
    store: LayoutStore,
    watch: bool,
    seen: Vec<String>,
}

impl Handler for StoreApp {
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        for held in self.store.handle(c, &ev) {
            match held.event() {
                Event::AuthOk { msg, .. } if self.watch => {
                    let id = c.request_id();
                    self.seen.push(format!("watch {}", id.value));
                    let _ = c.send(&enc(&UGWatchMsg {
                        request_id: id,
                        verb: Watchverb::add,
                        watchtype: Watchtype::eof,
                        acklevel: msg.acklevel,
                        path: b"/sys/schema",
                    }));
                }
                Event::Appmsg(m) => {
                    self.seen.push(format!(
                        "appmsg {} {}",
                        m.local_type,
                        String::from_utf8_lossy(m.error)
                    ));
                    let _ = c.leave();
                }
                Event::GwError(m) => {
                    self.seen
                        .push(format!("gw error {}", String::from_utf8_lossy(m.text)));
                }
                Event::GwMsg(m) => {
                    if let Ok(e) = GUEofMsg::decode(m.msg) {
                        self.seen.push(format!("eof {}", e.request_id.value));
                    }
                }
                Event::OpenEnd(_) => self.seen.push("open end".to_string()),
                Event::Records(_) => self.seen.push("records".to_string()),
                Event::FetchEnd(m) => self.seen.push(format!("fetch end {}", m.retcode)),
                _ => {}
            }
        }
    }
}

/// Runs a StoreApp of the order layout, with WATCH, against GW, and returns
/// what reached it.  A run that does not end within twenty seconds fails the
/// test.
fn run_store(gw: &Gateway, watch: bool) -> Vec<String> {
    let opts = Options {
        conn_backoff: Duration::ZERO,
        ..Options::new(&gw.addr)
    };
    let (tx, rx) = mpsc::channel();
    thread::spawn(move || {
        let mut app = StoreApp {
            store: LayoutStore::new(&[ORDER]).unwrap(),
            watch,
            seen: Vec::new(),
        };
        x2::run(&opts, &mut app, vec![]).unwrap();
        let _ = tx.send(app.seen);
    });
    rx.recv_timeout(Duration::from_secs(20))
        .expect("the run ended")
}

/// The Appmsg of the order layout on a gateway whose office gave it no number.
const NO_NUMBER: &str = "appmsg 2004 the office gave the layout no type number";

// Refuse a LayoutStore its open of /sys/schema, and check that the store
// registers its layout without publishing it and hides the refusal:
// 1. Make the gateway refuse an open of /sys/schema.
// 2. Run an app whose store holds the order layout.
// 3. Check that the gateway read the command appmsg <id> -create of the
//    order layout, and that /sys/schema holds no record.
// 4. Check that the app saw one Appmsg of type 2004, and no gateway error and
//    no end of the open.
#[test]
fn a_refused_store_registers_without_publishing() {
    let gw = Gateway::start();
    hold(&gw, Vec::new());
    gw.store.lock().unwrap().refuse.push("/sys/schema".into());
    let got = run_store(&gw, false);
    let st = gw.store.lock().unwrap();
    assert_eq!(st.cmds, [format!("appmsg {ORDER_ID} -create")]);
    assert!(st.recs.is_empty());
    assert!(st.more.iter().all(|(_, recs)| recs.is_empty()));
    assert!(st.fetches.is_empty());
    assert_eq!(got, [NO_NUMBER]);
}

// Run a LayoutStore against a cluster of acklevel 2, and check that it waits
// for the commit with a fetch of its last record at that acklevel:
// 1. Run an app whose store holds the order layout, on a gateway whose
//    cluster acklevel is 2.
// 2. Check that the store published one record and fetched [0, 1) at
//    acklevel 2 before any command reached the gateway.
// 3. Check that the gateway then read the command appmsg <id> -create of the
//    order layout.
// 4. Check that the app saw one Appmsg of type 2004, and none of the fetch's
//    records or its end.
#[test]
fn a_store_registers_at_the_end_of_its_fetch() {
    let gw = Gateway::start();
    gw.store.lock().unwrap().acklevel = 2;
    let got = run_store(&gw, false);
    let st = gw.store.lock().unwrap();
    assert_eq!(st.recs.len(), 1);
    assert_eq!(st.fetches, [(1, 0, 1, 2, 0)]);
    assert_eq!(st.cmds, [format!("appmsg {ORDER_ID} -create")]);
    assert_eq!(got, [NO_NUMBER]);
}

// Run a LayoutStore beside an app that keeps its own eof watch of /sys/schema
// at the cluster's acklevel, and check that every eof report reaches the app:
// 1. Run an app whose store holds the order layout, on a gateway whose
//    cluster acklevel is 2, and whose login adds an eof watch at acklevel 2.
// 2. Check that the gateway sent at least two eof reports, and that each one
//    reached the app under the id of the app's watch.
// 3. Check that the gateway read the command appmsg <id> -create of the order
//    layout once, and that the app saw one Appmsg of type 2004.
#[test]
fn an_eof_report_reaches_the_app() {
    let gw = Gateway::start();
    gw.store.lock().unwrap().acklevel = 2;
    let got = run_store(&gw, true);
    let st = gw.store.lock().unwrap();
    assert!(st.neof >= 2);
    let id = got[0].strip_prefix("watch ").expect("the app's watch");
    let mut want = vec![got[0].clone()];
    want.extend((0..st.neof).map(|_| format!("eof {id}")));
    want.push(NO_NUMBER.to_string());
    assert_eq!(got, want);
    assert_eq!(st.cmds, [format!("appmsg {ORDER_ID} -create")]);
}

// End a LayoutStore's fetch with retcode 1, and check that the store
// registers only after a fetch on the next connection ends with retcode 0:
// 1. Make the gateway end the next fetch with retcode 1 and cut its
//    connection.
// 2. Run an app whose store holds the order layout.
// 3. Check that the store fetched [0, 1) on the first connection and [1, 2)
//    on the second, after it published again, and that no command reached
//    the gateway before the second fetch.
// 4. Check that the gateway read the command appmsg <id> -create of the
//    order layout once, and that the app saw one Appmsg of type 2004 and none
//    of the fetch ends.
#[test]
fn a_failed_fetch_registers_nothing() {
    let gw = Gateway::start();
    gw.store.lock().unwrap().fail_fetch = true;
    let got = run_store(&gw, false);
    let st = gw.store.lock().unwrap();
    assert_eq!(st.fetches, [(1, 0, 1, 0, 0), (2, 1, 2, 0, 0)]);
    assert_eq!(st.cmds, [format!("appmsg {ORDER_ID} -create")]);
    assert_eq!(got, [NO_NUMBER]);
}
