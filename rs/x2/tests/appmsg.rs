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
// Source: rs/x2/tests/appmsg.rs
//

//! The app type numbers of the x2cli library against scripted gateway frames:
//! the ask for a layout's number, its answer and its end, the ask again after a
//! lost connection, the refusals, and the translation of a publish and of a
//! record, the message inside a keyed message included.  The conformance
//! comptests atf_x2cli.Appmsg and atf_x2cli.AppmsgField check the rest against
//! lib_x2cli.

use x2::x2cli::{Config, Refusal, X2cli};
use x2gen::Client_Signature;
use x2gen::Encode;
use x2gen::algo::{Signature, Uuid};
use x2gen::ams::ProcId;
use x2gen::x2::*;

/// The x2cli library's proc id, which its own request ids carry.
const CLI_PROC: u32 = 9;

/// Returns the app's request id VALUE.
fn app_id(value: u64) -> RequestId {
    RequestId {
        proc_id: ProcId { value: 1 },
        value,
    }
}

/// Returns stream 1 of partition 0, the id a read answer carries.
fn sid() -> StreamId {
    let mut id = StreamId::default();
    id.set_part(0);
    id.set_stream(1);
    id
}

/// Returns the write handle of sid(): the stream with lane 3.
fn handle() -> StreamId {
    let mut id = sid();
    id.set_lane(3);
    id
}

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

    /// Opens "s" under the app's id ID in MODE, and checks that the open went
    /// out.
    fn open(&mut self, id: RequestId, mode: Openmode) {
        let ret = self.x.open(id, b"s", mode, 0);
        assert_eq!(self.took(ret), Ok(()));
        assert_eq!(self.sent(UGOpenStreamMsg::TYPE).len(), 1);
    }

    /// Answers the open or reopen ID with the stream: its write handle for a
    /// write open (WRITE), and its id otherwise.
    fn answer(&mut self, id: RequestId, write: bool) {
        self.gw(&GUOpenStreamResponseMsg {
            request_id: id,
            stream_id: if write { handle() } else { sid() },
            name: b"/s",
            ..GUOpenStreamResponseMsg::default()
        });
    }

    /// Ends the open or reopen ID.
    fn end(&mut self, id: RequestId) {
        self.gw(&GUEndRequestMsg {
            request_id: id,
            ..GUEndRequestMsg::default()
        });
    }
}

/// The canonical text of the layout of ams.SampMengNewOrderReqMsg.
const ORDER: &str = x2gen::ams::SampMengNewOrderReqMsg::OPENACR;

/// The id the C++ x2write printed for the order layout.
const ORDER_ID: &str = "88a362a7-18a1-d740-702f-3a23d1de1f8c";

/// Returns the frame of a 12-byte message of type number TYP.
fn order(typ: u32) -> Vec<u8> {
    let mut ret = typ.to_le_bytes().to_vec();
    ret.extend_from_slice(&12u32.to_le_bytes());
    ret.extend_from_slice(&[0; 4]);
    ret
}

/// Returns the commands the last call sent.
fn cmds(cli: &Cli) -> Vec<(RequestId, String)> {
    cli.sent(UGCmdMsg::TYPE)
        .iter()
        .map(|f| {
            let m = UGCmdMsg::decode(f).unwrap();
            (
                m.request_id,
                String::from_utf8_lossy(m.payload).into_owned(),
            )
        })
        .collect()
}

/// Returns the layouts the last call settled: the app's number, the cluster's
/// and the refusal.
fn settled(cli: &Cli) -> Vec<(u32, u32, String)> {
    cli.sent(UAAppmsgMsg::TYPE)
        .iter()
        .map(|f| {
            let m = UAAppmsgMsg::decode(f).unwrap();
            (
                m.local_type,
                m.cluster_type,
                String::from_utf8_lossy(m.error).into_owned(),
            )
        })
        .collect()
}

/// Hands CLI an output message of command ID on LOGCAT.
fn output(cli: &mut Cli, id: RequestId, logcat: &str, text: &str) {
    cli.gw(&GUCmdOutputMsg {
        request_id: id,
        logcat: logcat.as_bytes(),
        text: text.as_bytes(),
        ..GUCmdOutputMsg::default()
    });
}

/// Starts CLI, registers the order layout before the login, logs in, and
/// returns the ask.
fn ask(cli: &mut Cli) -> RequestId {
    let ret = cli.x.start();
    assert_eq!(cli.took(ret), Ok(()));
    let ret = cli.x.appmsg_register(ORDER.as_bytes());
    assert_eq!(cli.took(ret), Ok(()));
    assert!(cmds(cli).is_empty());
    cli.login();
    let sent = cmds(cli);
    assert_eq!(sent.len(), 1);
    assert_eq!(sent[0].1, format!("appmsg {ORDER_ID} -create"));
    sent[0].0
}

// Register a layout before the login, answer its ask, and check that the app
// hears it once:
// 1. Register the order layout, and check that no command goes out until the
//    login, which sends one appmsg -create of its id.
// 2. Answer with the x2db.appmsg row the office prints for the first number,
//    type:first, and check that one UAAppmsgMsg carries it.
// 3. Answer the status line and the end, and check that neither reaches the
//    app.
#[test]
fn a_layout_settles_once() {
    let mut cli = Cli::new();
    let id = ask(&mut cli);
    output(
        &mut cli,
        id,
        "stdout",
        &format!("x2db.appmsg  appmsg:{ORDER_ID}  type:first"),
    );
    assert_eq!(settled(&cli), vec![(2004, 0x80000000, String::new())]);
    output(&mut cli, id, "stdout", "x2rest.Cmdstat  status:0  lines:1");
    assert!(cli.out.is_empty());
    cli.end(id);
    assert!(cli.out.is_empty());
}

// Lose the connection while an ask is out, and check that the next login asks
// again under another id, and that an answer to the first ask reaches the app
// as a UAGwMsg:
// 1. Register the order layout and log in.
// 2. Lose the connection, and log in again; check that a second ask goes out
//    under a new id.
// 3. Answer the first ask, and check that it reaches the app as UAGwMsg.
#[test]
fn a_login_asks_again() {
    let mut cli = Cli::new();
    let first = ask(&mut cli);
    cli.lost();
    cli.tick(1);
    cli.login();
    let second = cmds(&cli);
    assert_eq!(second.len(), 1);
    assert_ne!(second[0].0, first);
    output(&mut cli, first, "stderr", "late");
    assert_eq!(cli.sent(UAGwMsg::TYPE).len(), 1);
    assert!(settled(&cli).is_empty());
}

// Refuse layouts, and check each refusal:
// 1. Refuse the order layout on stderr twice, check that the app hears nothing
//    yet, end the ask, and check that one UAAppmsgMsg carries the first line.
// 2. Register a second layout of type 2004, and check that it is refused at
//    once, naming the first, with no ask.
// 3. On another client, end an ask with no output, and check that the end
//    refuses it.
// 4. Check that a text with no gendb.msg row is refused why 3.
#[test]
fn a_layout_is_refused() {
    let mut cli = Cli::new();
    let id = ask(&mut cli);
    output(&mut cli, id, "stderr", "appmsg: no layout");
    assert!(settled(&cli).is_empty());
    output(&mut cli, id, "stderr", "a second line");
    cli.end(id);
    assert_eq!(
        settled(&cli),
        vec![(2004, 0, "appmsg: no layout".to_string())]
    );
    let other = "gendb.msg  ctype:ams.OtherAppMsg  payloadhdr:ams.MsgHeader  type:2004  len:12  comment:\"\"\n";
    let ret = cli.x.appmsg_register(other.as_bytes());
    cli.took(ret).unwrap();
    let got = settled(&cli);
    assert_eq!(got.len(), 1);
    assert!(
        got[0]
            .2
            .starts_with("ams.SampMengNewOrderReqMsg registered type 2004 already, under layout ")
    );
    assert!(cmds(&cli).is_empty());
    let mut cli2 = Cli::new();
    let id = ask(&mut cli2);
    cli2.end(id);
    assert_eq!(
        settled(&cli2),
        vec![(
            2004,
            0,
            "the office gave the layout no type number".to_string()
        )]
    );
    let ret = cli2.x.appmsg_register(b"no layout here");
    assert_eq!(cli2.took(ret).unwrap_err().why, Refusal::why_unknown);
}

// Register a layout the office refused, register it again, and check that the
// second registration asks again and a refusal of the x2cli library's does not:
// 1. Register the order layout, log in, and end its ask with a stderr line, as
//    the office's refusal.
// 2. Register the same text again, and check that a second ask goes out under
//    another id.
// 3. End the second ask with no row, and check that the app hears a second
//    UAAppmsgMsg.
// 4. Register a layout of type 0, then the same text again, and check that the
//    second registration sends no ask and tells the app nothing.
#[test]
fn a_layout_the_office_refused_is_asked_again() {
    let mut cli = Cli::new();
    let first = ask(&mut cli);
    output(
        &mut cli,
        first,
        "stderr",
        "timed out: no ack for a type record",
    );
    cli.end(first);
    assert_eq!(
        settled(&cli),
        vec![(2004, 0, "timed out: no ack for a type record".to_string())]
    );
    let ret = cli.x.appmsg_register(ORDER.as_bytes());
    cli.took(ret).unwrap();
    let second = cmds(&cli);
    assert_eq!(second.len(), 1);
    assert_eq!(second[0].1, format!("appmsg {ORDER_ID} -create"));
    assert_ne!(second[0].0, first);
    assert!(settled(&cli).is_empty());
    cli.end(second[0].0);
    assert_eq!(
        settled(&cli),
        vec![(
            2004,
            0,
            "the office gave the layout no type number".to_string()
        )]
    );
    let zero =
        "gendb.msg  ctype:ams.Zero  payloadhdr:ams.MsgHeader  type:0  len:12  comment:\"\"\n";
    let ret = cli.x.appmsg_register(zero.as_bytes());
    cli.took(ret).unwrap();
    assert_eq!(settled(&cli).len(), 1);
    let ret = cli.x.appmsg_register(zero.as_bytes());
    cli.took(ret).unwrap();
    assert!(settled(&cli).is_empty());
    assert!(cmds(&cli).is_empty());
}

// Answer an ask with a stderr line from another office ahead of the writer's
// row, and check that the row settles the layout:
// 1. Register the order layout and log in.
// 2. Answer with a timeout of node 1's office on stderr, and check that the app
//    hears nothing.
// 3. Answer with the writer's x2db.appmsg row, and check that one UAAppmsgMsg
//    carries the number and no refusal.
// 4. End the ask, and check that the app hears nothing more.
#[test]
fn a_row_wins_over_a_stderr_line() {
    let mut cli = Cli::new();
    let id = ask(&mut cli);
    output(&mut cli, id, "stderr", "timed out: at x2txn-1-0 appmsg");
    assert!(settled(&cli).is_empty());
    output(
        &mut cli,
        id,
        "stdout",
        &format!("x2db.appmsg  appmsg:{ORDER_ID}  type:first"),
    );
    assert_eq!(settled(&cli), vec![(2004, 0x80000000, String::new())]);
    cli.end(id);
    assert!(settled(&cli).is_empty());
}

// Register layouts whose type numbers lie outside the app's numbers, and check
// that each is refused at once with no ask:
// 1. Register a layout of type 0 and one of type 0x80000000.
// 2. Check that each is told once, refused with the range in its text, and that
//    no command goes out after the login.
#[test]
fn a_type_outside_the_app_numbers_is_refused() {
    let mut cli = Cli::new();
    let ret = cli.x.start();
    cli.took(ret).unwrap();
    let mut got = Vec::new();
    for text in [
        "gendb.msg  ctype:ams.Zero  payloadhdr:ams.MsgHeader  type:0  len:8  comment:\"\"\n",
        "gendb.msg  ctype:ams.High  payloadhdr:ams.MsgHeader  type:2147483648  len:8  comment:\"\"\n",
    ] {
        let ret = cli.x.appmsg_register(text.as_bytes());
        cli.took(ret).unwrap();
        got.extend(settled(&cli));
    }
    assert_eq!(
        got,
        vec![
            (
                0,
                0,
                "ams.Zero has type 0, outside the app's numbers 1 to 2147483647".to_string()
            ),
            (
                2147483648,
                0,
                "ams.High has type 2147483648, outside the app's numbers 1 to 2147483647"
                    .to_string()
            ),
        ]
    );
    cli.login();
    assert!(cmds(&cli).is_empty());
}

// Publish messages of a registered layout, and check that the client refuses
// them until the layout settles and then sends them with the cluster's number,
// the message inside a keyed message too, and that a record reaches the app
// with the app's number:
// 1. Open a writer, and register the order layout.
// 2. Publish an order, and check that it is refused why 9.
// 3. Settle the layout with 0x80000005, publish the order and a keyed message
//    wrapping one, and check that each goes out with 0x80000005 inside.
// 4. Publish one with an ack, and check that it goes out with 0x80000005.
// 5. Hand the client a record of the two sent messages under a fetch, and
//    check that the app reads them under 2004 again.
#[test]
fn a_message_goes_out_and_comes_back_translated() {
    let mut cli = Cli::new();
    let id = ask(&mut cli);
    cli.open(app_id(1), Openmode::lane);
    let open = cli.sent(UGOpenStreamMsg::TYPE);
    let open_id = UGOpenStreamMsg::decode(&open[0]).unwrap().request_id;
    cli.answer(open_id, true);
    cli.end(open_id);
    let ret = cli.x.publish(sid(), 0, &order(2004));
    assert_eq!(cli.took(ret).unwrap_err().why, Refusal::why_unsettled);
    output(
        &mut cli,
        id,
        "stdout",
        &format!("x2db.appmsg  appmsg:{ORDER_ID}  type:2147483653"),
    );
    let mut keyed = Vec::new();
    KeyedMsg {
        key: b"k1",
        payload: &order(2004),
        ..KeyedMsg::default()
    }
    .encode_into(&mut keyed);
    let mut app = order(2004);
    app.extend_from_slice(&keyed);
    let ret = cli.x.publish(sid(), 0, &app);
    cli.took(ret).unwrap();
    let sent: Vec<Vec<u8>> = cli
        .sent(Seqmsg::TYPE)
        .iter()
        .map(|f| Seqmsg::decode(f).unwrap().payload.to_vec())
        .collect();
    assert_eq!(sent.len(), 2);
    assert_eq!(frame_type(&sent[0]), 0x80000005);
    assert_eq!(frame_type(&sent[1][sent[1].len() - 12..]), 0x80000005);
    let ret = cli.x.publish_ack(app_id(9), sid(), &order(2004));
    cli.took(ret).unwrap();
    let pubs = cli.sent(UGPubMsg::TYPE);
    assert_eq!(
        frame_type(UGPubMsg::decode(&pubs[0]).unwrap().record),
        0x80000005
    );
    let ret = cli.x.fetch(app_id(2), sid(), 0, 2, FetchFlags::default());
    cli.took(ret).unwrap();
    let payload: Vec<u8> = sent.concat();
    cli.gw(&Txnmsg {
        stream_id: sid(),
        nmsg: 2,
        payload: &payload,
        ..Txnmsg::default()
    });
    let recs = cli.sent(UARecordsMsg::TYPE);
    assert_eq!(recs.len(), 1);
    let rec = UARecordsMsg::decode(&recs[0]).unwrap();
    let txn = Txnmsg::decode(rec.txnmsg).unwrap();
    assert_eq!(frame_type(txn.payload), 2004);
    assert_eq!(frame_type(&txn.payload[txn.payload.len() - 12..]), 2004);
}

// Answer the app's query with records of the cluster's numbers, and check that
// the answer reaches the app with the app's number on each message of a
// registered layout, and the cluster's number on the others:
// 1. Register the order layout, log in, and settle it with 0x80000005.
// 2. Hand the client a GUQueryRecMsg of the app's whose records are a Txnmsg
//    of an order, a keyed message wrapping one and an order of 0x80000009, and
//    a bare keyed message wrapping an order.
// 3. Check that one UAGwMsg reaches the app with the whole answer.
// 4. Check that in the Txnmsg the order and the wrapped order read 2004, and
//    the order of 0x80000009 keeps its number.
// 5. Check that the bare keyed message keeps 0x80000005, as lib_x2cli leaves
//    a record that is no Txnmsg as it is.
#[test]
fn a_query_answer_comes_back_translated() {
    let mut cli = Cli::new();
    let id = ask(&mut cli);
    output(
        &mut cli,
        id,
        "stdout",
        &format!("x2db.appmsg  appmsg:{ORDER_ID}  type:2147483653"),
    );
    assert_eq!(settled(&cli), vec![(2004, 0x80000005, String::new())]);
    let mut keyed = Vec::new();
    KeyedMsg {
        key: b"k1",
        payload: &order(0x80000005),
        ..KeyedMsg::default()
    }
    .encode_into(&mut keyed);
    let mut payload = order(0x80000005);
    payload.extend_from_slice(&keyed);
    payload.extend_from_slice(&order(0x80000009));
    let mut rec = Vec::new();
    Txnmsg {
        stream_id: sid(),
        nmsg: 3,
        payload: &payload,
        ..Txnmsg::default()
    }
    .encode_into(&mut rec);
    rec.extend_from_slice(&keyed);
    cli.gw(&GUQueryRecMsg {
        request_id: app_id(5),
        rec: &rec,
    });
    let msgs = cli.sent(UAGwMsg::TYPE);
    assert_eq!(msgs.len(), 1);
    let gw = UAGwMsg::decode(&msgs[0]).unwrap();
    let answer = GUQueryRecMsg::decode(gw.msg).unwrap();
    assert_eq!(answer.request_id, app_id(5));
    let recs = frames(answer.rec);
    assert_eq!(recs.len(), 2);
    let txn = Txnmsg::decode(&recs[0]).unwrap();
    let inner = frames(txn.payload);
    assert_eq!(inner.len(), 3);
    assert_eq!(frame_type(&inner[0]), 2004);
    assert_eq!(frame_type(&inner[1][inner[1].len() - 12..]), 2004);
    assert_eq!(frame_type(&inner[2]), 0x80000009);
    assert_eq!(frame_type(&recs[1][recs[1].len() - 12..]), 0x80000005);
}
