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
// Source: rs/x2/tests/metric.rs
//

//! The app's metrics of the x2cli library against scripted gateway frames: what goes
//! out in which order, the restate on each login, the coalescing of values, the
//! request ids of a definition and the refusal that comes back under one, and the
//! settle.  The wire forms are the gateway's to check (atf_x2 metric.func, metric.error, metric.bound).

use x2::x2cli::{Config, METRIC_ID_BASE, MetricId, X2cli, metric_id_q};
use x2gen::Client_Signature;
use x2gen::Encode;
use x2gen::algo::{Signature, Uuid};
use x2gen::ams::ProcId;
use x2gen::x2::*;

/// The x2cli library's proc id, which its own request ids carry.
const CLI_PROC: u32 = 9;

/// Returns the type of FRAME.
fn frame_type(frame: &[u8]) -> u32 {
    u32::from_le_bytes([frame[0], frame[1], frame[2], frame[3]])
}

/// Returns the frames of BUF, whole and in order.
fn frames(buf: &[u8]) -> Vec<Vec<u8>> {
    let mut ret = Vec::new();
    let mut off = 0;
    while off + 8 <= buf.len() {
        let len = u32::from_le_bytes([buf[off + 4], buf[off + 5], buf[off + 6], buf[off + 7]]);
        ret.push(buf[off..off + len as usize].to_vec());
        off += len as usize;
    }
    ret
}

/// One x2cli library and what its last call produced: the frames it sent
/// the gateway and the events it sent the app, in one list, and its orders.
struct Cli {
    x: X2cli,
    out: Vec<Vec<u8>>,
    dial: bool,
    hangup: bool,
}

impl Cli {
    /// Returns an x2cli library that dials one gateway and asks for no
    /// heartbeats.
    fn new() -> Cli {
        Cli::with(Config {
            proc_id: ProcId { value: CLI_PROC },
            ngw: 1,
            conn_max_retry: 6,
            ..Config::default()
        })
    }

    /// Returns an x2cli library made with CFG.
    fn with(cfg: Config) -> Cli {
        Cli {
            x: X2cli::new(cfg),
            out: Vec::new(),
            dial: false,
            hangup: false,
        }
    }

    /// Takes what the last call produced, and returns RET, what it returned.
    fn took<T>(&mut self, ret: T) -> T {
        let o = self.x.output();
        let mut out = frames(&o.gw);
        out.extend(frames(&o.events));
        o.gw.clear();
        o.events.clear();
        self.dial = std::mem::take(&mut o.dial);
        self.hangup = std::mem::take(&mut o.hangup);
        self.out = out;
        ret
    }

    /// Hands the x2cli library the gateway's message MSG.
    fn gw<M: Encode>(&mut self, msg: &M) {
        let mut frame = Vec::new();
        msg.encode_into(&mut frame);
        self.x.gateway(&frame);
        self.took(());
    }

    /// Reports how a dial went.
    fn dialed(&mut self, ok: bool) {
        self.x.dialed(ok);
        self.took(());
    }

    /// Reports that the connection was lost.
    fn lost(&mut self) {
        self.x.lost();
        self.took(());
    }

    /// Reports the time NOW, in seconds.
    fn tick(&mut self, now: u64) {
        self.x.tick(now * 1_000_000_000);
        self.took(());
    }

    /// Returns the frames of type TYP the last call sent.
    fn sent(&self, typ: u32) -> Vec<Vec<u8>> {
        self.out
            .iter()
            .filter(|f| frame_type(f) == typ)
            .cloned()
            .collect()
    }

    /// Dials, connects and logs in.
    fn login(&mut self) {
        self.dialed(true);
        self.gw(&GUConnectMsg {
            signature: Signature {
                signature: Client_Signature,
            },
            fsid: Uuid { value: [1; 16] },
            ..GUConnectMsg::default()
        });
        self.gw(&GUAuthMsg {
            status: AuthStatus::success,
            ..GUAuthMsg::default()
        });
        assert_eq!(self.sent(UAAuthOkMsg::TYPE).len(), 1);
    }
}

/// Returns a started x2cli library, with the metric frames its last call sent as
/// (type, index, value, n, name) rows.
fn started() -> Cli {
    let mut cli = Cli::new();
    let ret = cli.x.start();
    assert_eq!(cli.took(ret), Ok(()));
    cli
}

/// A metric message among the last call's frames: its type, index, value, count, name
/// and request id.
type Row = (u32, u32, u64, u64, String, RequestId);

/// Returns the metric messages, and the end requests, the last call sent, in order.
fn rows(cli: &Cli) -> Vec<Row> {
    let mut ret = Vec::new();
    for f in &cli.out {
        match frame_type(f) {
            UGDefMetricMsg::TYPE => {
                let m = UGDefMetricMsg::decode(f).unwrap();
                ret.push((
                    UGDefMetricMsg::TYPE,
                    m.metric_index,
                    0,
                    0,
                    String::from_utf8_lossy(m.metric_name).into_owned(),
                    m.request_id,
                ));
            }
            UGPubMetricMsg::TYPE => {
                let m = UGPubMetricMsg::decode(f).unwrap();
                ret.push((
                    UGPubMetricMsg::TYPE,
                    m.metric_index,
                    m.vlast,
                    m.n,
                    String::new(),
                    RequestId::default(),
                ));
            }
            UGUndefMetricMsg::TYPE => {
                let m = UGUndefMetricMsg::decode(f).unwrap();
                ret.push((
                    UGUndefMetricMsg::TYPE,
                    m.metric_index,
                    0,
                    0,
                    String::new(),
                    RequestId::default(),
                ));
            }
            UGEndRequestMsg::TYPE => {
                let m = UGEndRequestMsg::decode(f).unwrap();
                ret.push((UGEndRequestMsg::TYPE, 0, 0, 0, String::new(), m.request_id));
            }
            _ => {}
        }
    }
    ret
}

/// Takes what the x2cli library holds for the loop, as the loop does after a call.
fn take(cli: &mut Cli) {
    cli.took(());
}

/// Define metrics before the login, set one three times, log in, and check what goes
/// out and when: nothing before the login; then each definition in the order the app
/// defined it, a's followed by its one value, 3 with 3 updates; two sets taken once go
/// out once; a retirement goes out, and its index is not given to the next metric.
#[test]
fn define_set_undef() {
    let mut cli = started();
    let a = cli
        .x
        .metric_def(b"app.a", MetricType::gauge, Unit::count, b"app_a");
    let b = cli
        .x
        .metric_def(b"app.b", MetricType::counter, Unit::count, b"");
    assert_eq!(
        cli.x
            .metric_def(b"app.a", MetricType::gauge, Unit::count, b""),
        a
    );
    cli.x.metric_set(a, 1);
    cli.x.metric_set(a, 2);
    cli.x.metric_set(a, 3);
    take(&mut cli);
    assert!(rows(&cli).is_empty());
    cli.login();
    let sent = rows(&cli);
    assert_eq!(sent.len(), 3);
    assert_eq!(
        (sent[0].0, sent[0].4.as_str()),
        (UGDefMetricMsg::TYPE, "app.a")
    );
    assert_eq!(sent[0].5, a.request_id(ProcId { value: CLI_PROC }));
    assert_eq!(
        (sent[1].0, sent[1].2, sent[1].3),
        (UGPubMetricMsg::TYPE, 3, 3)
    );
    assert_eq!(
        (sent[2].0, sent[2].4.as_str()),
        (UGDefMetricMsg::TYPE, "app.b")
    );
    assert!(metric_id_q(sent[0].5) && metric_id_q(sent[2].5));
    assert_eq!(sent[0].5.value, METRIC_ID_BASE);
    assert_eq!(sent[0].5.proc_id.value, CLI_PROC);
    cli.x.metric_set(a, 4);
    cli.x.metric_set(a, 5);
    take(&mut cli);
    let sent = rows(&cli);
    assert_eq!(sent.len(), 1);
    assert_eq!(
        (sent[0].0, sent[0].2, sent[0].3),
        (UGPubMetricMsg::TYPE, 5, 5)
    );
    cli.x.metric_undef(b);
    take(&mut cli);
    let sent = rows(&cli);
    assert_eq!(
        (sent.len(), sent[0].0, sent[0].1),
        (1, UGUndefMetricMsg::TYPE, 1)
    );
    let d = cli
        .x
        .metric_def(b"app.d", MetricType::gauge, Unit::count, b"");
    assert_eq!(d, MetricId(2));
}

/// Lose the connection and log in again, and check that the whole table is owed to
/// the new session in definition order, that a metric set during the outage goes
/// out once and not first, and that a retired one is not restated.
#[test]
fn restate_in_definition_order() {
    let mut cli = started();
    cli.x
        .metric_def(b"app.a", MetricType::gauge, Unit::count, b"");
    let b = cli
        .x
        .metric_def(b"app.b", MetricType::gauge, Unit::count, b"");
    let e = cli
        .x
        .metric_def(b"app.e", MetricType::gauge, Unit::count, b"");
    cli.login();
    cli.x.metric_undef(e);
    take(&mut cli);
    cli.lost();
    cli.tick(1);
    cli.x.metric_set(b, 9);
    take(&mut cli);
    assert!(rows(&cli).is_empty());
    cli.login();
    let sent = rows(&cli);
    assert_eq!(sent.len(), 3);
    assert_eq!(sent[0].4, "app.a");
    assert_eq!(sent[1].4, "app.b");
    assert_eq!((sent[2].0, sent[2].2), (UGPubMetricMsg::TYPE, 9));
}

/// A refusal of a definition reaches the app under the definition's id, live or
/// retired, and ends nothing.
#[test]
fn refusal_ends_nothing() {
    let mut cli = started();
    let a = cli
        .x
        .metric_def(b"app.a", MetricType::gauge, Unit::count, b"");
    cli.login();
    let id = a.request_id(ProcId { value: CLI_PROC });
    cli.gw(&GUErrorMsg {
        request_id: id,
        reason: Reason::Unauthorized,
        text: b"need w on /sys/cap/metric",
    });
    let told = cli.sent(UAGwErrorMsg::TYPE);
    assert_eq!(told.len(), 1);
    assert_eq!(UAGwErrorMsg::decode(&told[0]).unwrap().request_id, id);
    cli.x.metric_undef(a);
    take(&mut cli);
    cli.gw(&GUErrorMsg {
        request_id: id,
        reason: Reason::Unauthorized,
        text: b"late",
    });
    assert_eq!(cli.sent(UAGwErrorMsg::TYPE).len(), 1);
    assert!(cli.sent(UAEndedMsg::TYPE).is_empty());
    assert!(!cli.x.ended());
}

/// Ask to settle, and check that the request goes out behind the table, once, and
/// that its answer settles and reaches the app.
#[test]
fn settle() {
    let mut cli = started();
    let a = cli
        .x
        .metric_def(b"app.a", MetricType::gauge, Unit::count, b"");
    cli.x.metric_set(a, 1);
    cli.x.metric_settle_ask();
    assert!(!cli.x.metric_settled());
    cli.login();
    let sent = rows(&cli);
    assert_eq!(sent.len(), 3);
    assert_eq!(sent[2].0, UGEndRequestMsg::TYPE);
    assert!(!cli.x.metric_settled());
    cli.gw(&GUEndRequestMsg {
        request_id: sent[2].5,
        ..GUEndRequestMsg::default()
    });
    assert!(cli.x.metric_settled());
    assert_eq!(cli.sent(UAGwMsg::TYPE).len(), 1);
    take(&mut cli);
    assert!(rows(&cli).is_empty());
    // the next login's session holds none of it: the request goes out again, and the
    // settle is not done until its answer
    cli.lost();
    cli.tick(1);
    cli.login();
    let sent = rows(&cli);
    assert_eq!(sent.len(), 3);
    assert_eq!(sent[2].0, UGEndRequestMsg::TYPE);
    assert!(!cli.x.metric_settled());
}
