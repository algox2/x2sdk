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
// Source: rs/x2/tests/run.rs
//

//! The loop against a scripted gateway: each test runs an app on `x2::run`,
//! and checks what the app's handler and inputs saw, what the calls returned,
//! and what the gateway holds.

mod gateway;

use std::io;
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::{Duration, Instant};

use gateway::Gateway;
use x2::{Client, Error, Event, Handler, Input, Options, Refusal};
use x2gen::x2::UASyncEndMsg;
use x2gen::x2::{FetchFlags, MetricType, Openmode, Reason, RequestId, StreamId, Unit};

/// Returns the options that dial GW at once after a loss.
fn opts(gw: &Gateway) -> Options {
    Options {
        conn_backoff: Duration::ZERO,
        ..Options::new(&gw.addr)
    }
}

/// Returns the fetch flags every read here uses.
fn flags() -> FetchFlags {
    let mut ret = FetchFlags::default();
    ret.set_acklevel(1);
    ret
}

/// An app that writes three records, syncs, reads them back and leaves.
#[derive(Default)]
struct RoundTrip {
    open: Option<RequestId>,
    fetch: Option<RequestId>,
    sid: StreamId,
    synced: Option<u64>,
    read: Vec<(u64, String)>,
    ended: bool,
}

impl Handler for RoundTrip {
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        match ev {
            Event::AuthOk { .. } if self.open.is_none() => {
                let id = c.request_id();
                self.open = Some(id);
                c.open(id, "/s", Openmode::append, 0).unwrap();
            }
            Event::Opened(m) => {
                self.sid = m.stream_id;
                let recs: Vec<u8> = ["r0", "r1", "r2"]
                    .iter()
                    .flat_map(|t| x2::raw_record(t.as_bytes()))
                    .collect();
                c.publish(m.stream_id, m.eof, &recs).unwrap();
                c.sync(m.stream_id).unwrap();
            }
            Event::SyncEnd(m) => {
                assert_eq!(m.why, UASyncEndMsg::why_answered);
                self.synced = Some(m.eof);
                let id = c.request_id();
                self.fetch = Some(id);
                c.fetch(id, self.sid, 0, m.eof, flags()).unwrap();
            }
            Event::Records(r) => {
                for rec in x2::messages(&r, self.sid) {
                    self.read
                        .push((rec.seq, String::from_utf8_lossy(rec.data).into_owned()));
                }
            }
            Event::FetchEnd(m) if Some(m.request_id) == self.fetch => {
                c.leave().unwrap();
            }
            Event::Ended(m) => {
                assert_eq!(m.reason, Reason::Success);
                self.ended = true;
            }
            _ => {}
        }
    }
}

// Write three records, sync them, read them back and leave, and check that
// the run returns Ok:
// 1. At the login, open /s for append.
// 2. At the open's answer, publish three records from its eof, and sync.
// 3. At the sync's end, fetch from 0 to the eof it answered, which the gateway
//    sends as a record of two messages and a record of one.
// 4. At the fetch's end, leave.
// 5. Check that the run returns Ok after Ended, that the sync answered eof 3,
//    and that the read holds the three records at seqnos 0 to 2.
#[test]
fn a_round_trip_ends_when_the_app_leaves() {
    let gw = Gateway::start();
    let mut app = RoundTrip::default();
    x2::run(&opts(&gw), &mut app, vec![]).unwrap();
    assert!(app.ended);
    assert_eq!(app.synced, Some(3));
    let want: Vec<(u64, String)> = (0..3).map(|i| (i, format!("r{i}"))).collect();
    assert_eq!(app.read, want);
}

/// A producer that publishes what its feed sends, replays from the eof of
/// every reopen, and leaves once the stream holds every record.
#[derive(Default)]
struct Producer {
    open: Option<RequestId>,
    sid: Option<StreamId>,
    /// The records, by seqno, and the seqno of the next one to publish.
    source: Vec<String>,
    next: u64,
    /// The eof of every answer of the open, and the seqno of the first
    /// publish after each.
    eofs: Vec<u64>,
    /// The feed ended, and a sync is out.
    done: bool,
    syncing: bool,
    /// The refusals the producer did not expect.
    odd: Vec<Refusal>,
}

impl Producer {
    /// Publishes the records from the next seqno on, one per call, until the
    /// x2cli library refuses one; then syncs once every record is out and the
    /// feed ended.
    fn publish(&mut self, c: &mut Client) {
        let Some(sid) = self.sid else {
            return;
        };
        while (self.next as usize) < self.source.len() {
            let rec = x2::raw_record(self.source[self.next as usize].as_bytes());
            match c.publish(sid, self.next, &rec) {
                Ok(()) => self.next += 1,
                Err(r) if r.why == Refusal::why_no_room || r.why == Refusal::why_not_open => return,
                Err(r) => {
                    self.odd.push(r);
                    return;
                }
            }
        }
        if self.done && !self.syncing {
            self.syncing = c.sync(sid).is_ok();
        }
    }
}

impl Handler for Producer {
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        match ev {
            Event::AuthOk { .. } if self.open.is_none() => {
                let id = c.request_id();
                self.open = Some(id);
                c.open(id, "/s", Openmode::lane, 0).unwrap();
            }
            // every answer, a reopen's included, says where the stream ends,
            // and the producer publishes from there before it takes another
            // input
            Event::Opened(m) => {
                self.sid = Some(m.stream_id);
                self.next = m.eof;
                self.eofs.push(m.eof);
                self.publish(c);
            }
            Event::PubRoom(_) => self.publish(c),
            Event::SyncEnd(m) => {
                self.syncing = false;
                if m.why == UASyncEndMsg::why_answered && m.eof as usize == self.source.len() {
                    c.leave().unwrap();
                }
            }
            _ => {}
        }
    }
}

// Publish records from a feed through a gateway that loses one with the
// connection, and check that the producer replays from the reopen's eof
// before it takes another record, so every record lands once and in order:
// 1. Start a gateway that drops the record at seqno 5, and cuts the
//    connection at it.
// 2. Feed 100 records from a thread of the test's, one a millisecond, and end
//    the feed.
// 3. At each answer of the open, publish from its eof; at the end of the
//    feed, sync once every record is out, and leave when the stream holds
//    them all.
// 4. Check that the run returns Ok, that the open answered eof 0 and then 5,
//    that the first record on the second connection went at seqno 5, that
//    no publish was refused for any reason but pubcredit and a closed
//    connection, and that the gateway holds the 100 records once each, in
//    order.
#[test]
fn a_publish_after_a_reopen_goes_at_the_reopen_eof() {
    let gw = Gateway::start();
    gw.store.lock().unwrap().lose_at = Some(5);
    let (input, feed) = Input::queue(
        |p: &mut Producer, c: &mut Client, text: String| {
            p.source.push(text);
            p.publish(c);
        },
        |p: &mut Producer, c: &mut Client| {
            p.done = true;
            p.publish(c);
        },
    );
    // the records come while the connection drops and comes back, so some
    // reach the loop between the reopen's answer and the next frame
    let feeder = thread::spawn(move || {
        for i in 0..100 {
            assert!(feed.send(format!("rec-{i:02}")));
            thread::sleep(Duration::from_millis(1));
        }
    });
    let mut app = Producer::default();
    x2::run(&opts(&gw), &mut app, vec![input]).unwrap();
    feeder.join().unwrap();
    assert_eq!(app.eofs, vec![0, 5]);
    assert_eq!(app.odd, vec![]);
    let st = gw.store.lock().unwrap();
    let first2 = st.seqs.iter().find(|(conn, _)| *conn == 2).map(|s| s.1);
    assert_eq!(first2, Some(5));
    let want: Vec<String> = (0..100).map(|i| format!("rec-{i:02}")).collect();
    assert_eq!(st.texts(), want);
}

/// A producer that publishes twenty records at once and the rest of a burst
/// at PubRoom.
#[derive(Default)]
struct Burst {
    sid: Option<StreamId>,
    next: u64,
    /// The seqno each pubcredit refusal named, and the PubRooms that came.
    refused: Vec<u64>,
    npubroom: u32,
}

impl Burst {
    /// Publishes the records from the next seqno to 20 in one call, and moves
    /// the next seqno past the ones that went out; syncs once all did.
    fn publish(&mut self, c: &mut Client) {
        let Some(sid) = self.sid else {
            return;
        };
        let recs: Vec<u8> = (self.next..20)
            .flat_map(|i| x2::raw_record(format!("b{i:02}").as_bytes()))
            .collect();
        match c.publish(sid, self.next, &recs) {
            Ok(()) => {
                self.next = 20;
                c.sync(sid).unwrap();
            }
            Err(r) => {
                assert_eq!(r.why, Refusal::why_no_room);
                self.refused.push(r.seq);
                self.next = r.seq;
            }
        }
    }
}

impl Handler for Burst {
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        match ev {
            Event::AuthOk { .. } => {
                let id = c.request_id();
                c.open(id, "/s", Openmode::lane, 0).unwrap();
            }
            Event::Opened(m) => {
                self.sid = Some(m.stream_id);
                self.next = m.eof;
                self.publish(c);
            }
            Event::PubRoom(_) => {
                self.npubroom += 1;
                self.publish(c);
            }
            Event::SyncEnd(m) if m.eof == 20 => c.leave().unwrap(),
            _ => {}
        }
    }
}

// Publish twenty records in one call past a grant of 400 bytes, and check that
// pubcredit stops the publish at a record, which the refusal names, and that
// PubRoom says when to publish from there:
// 1. At the open's answer, publish records 0 to 19 in one call.
// 2. At each refusal, keep the seqno it names; at PubRoom, publish from it.
// 3. Sync once all went out, and leave when the sync answers eof 20.
// 4. Check that the first refusal named a seqno between 1 and 19, that
//    PubRoom came once per refusal, and that the gateway holds the twenty
//    records in order.
#[test]
fn a_publish_past_the_grant_waits_for_pubroom() {
    let gw = Gateway::start();
    let mut app = Burst::default();
    x2::run(&opts(&gw), &mut app, vec![]).unwrap();
    assert!(!app.refused.is_empty() && (1..20).contains(&app.refused[0]));
    assert_eq!(app.npubroom as usize, app.refused.len());
    let want: Vec<String> = (0..20).map(|i| format!("b{i:02}")).collect();
    assert_eq!(gw.store.lock().unwrap().texts(), want);
}

/// An app that records what it saw of the loop: the logins, the why and the
/// error of each Unreachable, the lines with whether a login came before
/// each, and the end.
#[derive(Default)]
struct Recorder {
    nauth: u32,
    unreachable: Vec<(u8, String)>,
    lines: Vec<(String, bool)>,
    ended: Option<Reason>,
}

impl Handler for Recorder {
    fn event(&mut self, _c: &mut Client, ev: Event<'_>) {
        match ev {
            Event::AuthOk { .. } => self.nauth += 1,
            Event::Unreachable { msg, error } => self.unreachable.push((msg.why, error.into())),
            Event::Ended(m) => self.ended = Some(m.reason),
            _ => {}
        }
    }
}

// Dial a rotation of two gateways through a dialer hook that refuses every
// dial, with two retries and a backoff of 300 ms, and check the dials:
// 1. Run with the hook, which notes each dial's address and time and fails it.
// 2. Check that the run returns the end Gateway_unreachable, whose text is the
//    hook's failure and whose gateway is the one dialed last, and that the
//    handler saw Unreachable once, why 0 with the hook's failure, and then
//    Ended.
// 3. Check that the hook saw six dials, alternating between the two
//    gateways, and at least 300 ms between two dials of one gateway, less the
//    tick's slack.
#[test]
fn the_dials_keep_the_budget_and_the_backoff() {
    let dials: Arc<Mutex<Vec<(String, Instant)>>> = Arc::default();
    let seen = dials.clone();
    let opts = Options {
        conn_max_retry: 2,
        conn_backoff: Duration::from_millis(300),
        dialer: Some(Arc::new(move |addr: &str| {
            seen.lock()
                .unwrap()
                .push((addr.to_string(), Instant::now()));
            Err(io::Error::new(
                io::ErrorKind::ConnectionRefused,
                "refused by the hook",
            ))
        })),
        ..Options::new("gw0:1,gw1:2")
    };
    let mut app = Recorder::default();
    let ret = x2::run(&opts, &mut app, vec![]);
    match ret {
        Err(Error::Ended {
            reason, text, gw, ..
        }) => {
            assert_eq!(reason, Reason::Gateway_unreachable);
            assert_eq!(text, "refused by the hook");
            assert_eq!(gw.as_deref(), Some("gw1:2"));
        }
        other => panic!("the run returned {other:?}"),
    }
    assert_eq!(
        app.unreachable,
        vec![(0, "refused by the hook".to_string())]
    );
    assert_eq!(app.ended, Some(Reason::Gateway_unreachable));
    let dials = dials.lock().unwrap();
    let addrs: Vec<&str> = dials.iter().map(|d| d.0.as_str()).collect();
    assert_eq!(
        addrs,
        ["gw0:1", "gw1:2", "gw0:1", "gw1:2", "gw0:1", "gw1:2"]
    );
    for pair in dials.windows(3) {
        let gap = pair[2].1 - pair[0].1;
        assert!(
            gap >= Duration::from_millis(250),
            "two dials of one gateway {gap:?} apart"
        );
    }
}

/// An app that notes the transport facts of each login and each lost
/// connection, publishes one record at the open's first answer, and leaves at
/// the second login.
#[derive(Default)]
struct Witness {
    open: Option<RequestId>,
    facts: Vec<String>,
}

impl Handler for Witness {
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        match ev {
            Event::AuthOk { addr, .. } => {
                self.facts.push(format!("auth {addr}"));
                if self.open.is_some() {
                    c.leave().unwrap();
                } else {
                    let id = c.request_id();
                    self.open = Some(id);
                    c.open(id, "/s", Openmode::lane, 0).unwrap();
                }
            }
            Event::Opened(m) if !m.reopen => {
                c.publish(m.stream_id, m.eof, &x2::raw_record(b"x"))
                    .unwrap();
            }
            Event::Disconnected { addr, error, .. } => {
                self.facts.push(format!("disconnected {addr} {error:?}"));
            }
            _ => {}
        }
    }
}

// Lose a connection that the gateway closes, and check that the loop gives
// the logins and the losses the gateway's address and the socket's error:
// 1. Start a gateway that closes the connection at the first record.
// 2. At the login, open /s; at the answer, publish one record; at the second
//    login, leave.
// 3. Check that each login and each loss names the gateway's address, and
//    that each loss has no error, since the gateway closed the first
//    connection and the app's leave hung up the second.
#[test]
fn the_events_carry_the_gateway_address_and_the_error() {
    let gw = Gateway::start();
    gw.store.lock().unwrap().lose_at = Some(0);
    let mut app = Witness::default();
    x2::run(&opts(&gw), &mut app, vec![]).unwrap();
    let a = &gw.addr;
    assert_eq!(
        app.facts,
        [
            format!("auth {a}"),
            format!("disconnected {a} \"\""),
            format!("auth {a}"),
            format!("disconnected {a} \"\""),
        ]
    );
}

// Register a line input that the gate holds until the login, and check that
// the loop hands each line after the login and the end after the lines:
// 1. Run with the lines "a" and "b", gated on a login.
// 2. At each line, note whether a login came first; at the end, leave.
// 3. Check that the run returns Ok, and that both lines came after the login.
#[test]
fn a_gated_input_waits_for_its_gate() {
    let gw = Gateway::start();
    let lines = Input::lines(
        &b"a\nb\n"[..],
        |r: &mut Recorder, _c: &mut Client, line: Vec<u8>| {
            let text = String::from_utf8(line).unwrap();
            r.lines.push((text, r.nauth > 0));
        },
        |_r: &mut Recorder, c: &mut Client, err: Option<io::Error>| {
            assert!(err.is_none());
            c.leave().unwrap();
        },
    )
    .gate(|r: &Recorder, _c: &Client| r.nauth > 0);
    let mut app = Recorder::default();
    x2::run(&opts(&gw), &mut app, vec![lines]).unwrap();
    assert_eq!(
        app.lines,
        vec![("a".to_string(), true), ("b".to_string(), true)]
    );
    assert_eq!(app.ended, Some(Reason::Success));
}

// End the run with an error of the app's, and check that the run returns it
// once the handler saw Ended:
// 1. At the login, publish on a stream no open answered, and fail the run
//    with the name of the refusal's why.
// 2. Check that the refusal is why 3 at the publish's seq, and that the run
//    returns the app's error after Ended reached the handler.
#[test]
fn a_failed_run_returns_the_apps_error() {
    struct Failer {
        ended: bool,
    }
    impl Handler for Failer {
        fn event(&mut self, c: &mut Client, ev: Event<'_>) {
            match ev {
                Event::AuthOk { .. } => {
                    let r = c.publish(gateway::sid(), 9, &x2::raw_record(b"x"));
                    assert_eq!(
                        r,
                        Err(Refusal {
                            why: Refusal::why_unknown,
                            seq: 9
                        })
                    );
                    c.fail(Refusal::why_print(r.unwrap_err().why));
                }
                Event::Ended(_) => self.ended = true,
                _ => {}
            }
        }
    }
    let gw = Gateway::start();
    let mut app = Failer { ended: false };
    let ret = x2::run(&opts(&gw), &mut app, vec![]);
    assert!(app.ended);
    match ret {
        Err(Error::App(e)) => assert!(e.to_string().contains("unknown"), "{e}"),
        other => panic!("the run returned {other:?}"),
    }
}

// Run the round trip on tokio, and check that it ends as the blocking loop's
// does:
// 1. Run the round trip app on x2::tokio::run as a task that tokio::spawn
//    starts, which takes only a future that is Send.
// 2. Check that the run returns Ok, and that the read holds the three
//    records.
#[cfg(feature = "tokio")]
#[test]
fn a_round_trip_runs_on_tokio() {
    let gw = Gateway::start();
    let opts = opts(&gw);
    let rt = tokio::runtime::Builder::new_current_thread()
        .enable_time()
        .build()
        .unwrap();
    let app = rt.block_on(async move {
        tokio::spawn(async move {
            let mut app = RoundTrip::default();
            x2::tokio::run(&opts, &mut app, vec![]).await.unwrap();
            app
        })
        .await
        .unwrap()
    });
    assert!(app.ended);
    assert_eq!(app.read.len(), 3);
}

/// An app that publishes its metrics through its session: the handler tells the link
/// every event, and the timer publishes the MetricDb, which writes through the sink.
struct Metrics {
    link: x2::MetricLink,
}

impl Handler for Metrics {
    fn event(&mut self, _c: &mut Client, ev: Event<'_>) {
        self.link.event(&ev);
    }
}

// Publish a MetricDb through a gateway session, lose the connection, and check that
// the new login defines the metrics again and that a refusal is kept and ends nothing:
// 1. Define a and b in a MetricDb whose sink is the session's, set a to 7, and publish
//    on a timer.  The gateway refuses b, and drops the connection after a's value.
// 2. Check that the gateway read a's definition and then its value on the first
//    connection.
// 3. Check that the second connection's login defined both again, and that b's
//    refusal reached the link and ended nothing.
#[test]
fn a_metric_db_publishes_through_the_session() {
    let gw = Gateway::start();
    {
        let mut st = gw.store.lock().unwrap();
        st.refuse_metric.push("app.b".to_string());
        st.cut_metric = true;
    }
    let link = x2::MetricLink::new();
    let proc_id = x2gen::ams::ProcId { value: 5 };
    let mut o = opts(&gw);
    o.proc_id = Some(proc_id);
    let (input, sink) = link.session::<Metrics>();
    let mut db = lib_ams::MetricDb::new(proc_id, "app", None);
    db.set_sink(Box::new(sink));
    let a = db
        .def("a", MetricType::gauge, Unit::count, false, "app_a")
        .unwrap();
    db.def("b", MetricType::gauge, Unit::count, false, "app_b");
    db.set(a, 7);
    let refused = Arc::new(Mutex::new(Vec::new()));
    let tick = {
        let (link, refused, store) = (link.clone(), refused.clone(), gw.store.clone());
        let mut db = db;
        Input::every(
            Duration::from_millis(20),
            move |_app: &mut Metrics, c: &mut Client| {
                db.publish();
                refused.lock().unwrap().extend(link.take_refused());
                if store
                    .lock()
                    .unwrap()
                    .metrics
                    .iter()
                    .any(|r| r == "def 2 1 app.b")
                {
                    c.leave().unwrap();
                }
            },
        )
    };
    let mut app = Metrics { link: link.clone() };
    x2::run(&o, &mut app, vec![input, tick]).unwrap();
    let rows = gw.store.lock().unwrap().metrics.clone();
    let at = |row: &str| rows.iter().position(|r| r == row);
    // None orders before Some, so both rows must be there before their order means anything
    let (def, value) = (at("def 1 0 app.a"), at("pub 1 0 7 1"));
    assert!(def.is_some() && value.is_some() && def < value, "{rows:?}");
    assert!(
        at("def 2 0 app.a").is_some() && at("def 2 1 app.b").is_some(),
        "{rows:?}"
    );
    assert!(
        refused
            .lock()
            .unwrap()
            .iter()
            .any(|r| r.starts_with("app.b: "))
    );
}
