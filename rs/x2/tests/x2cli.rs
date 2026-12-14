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
// Source: rs/x2/tests/x2cli.rs
//

//! The x2cli library against scripted gateway frames: each test calls the
//! x2cli library with the app's requests, the loop's reports and the gateway's
//! answers, and checks the frames it sends the gateway, the orders it gives the
//! loop and the events it sends the app, as the x2cli contract
//! (txt/x2/x2cli.md) has them.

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

    /// Returns the types of the frames the last call sent.
    fn types(&self) -> Vec<u32> {
        self.out.iter().map(|f| frame_type(f)).collect()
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

    /// Starts the x2cli library and logs in.
    fn start() -> Cli {
        let mut cli = Cli::new();
        let ret = cli.x.start();
        assert_eq!(cli.took(ret), Ok(()));
        assert!(cli.dial);
        cli.login();
        cli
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

// Release an append open that a login sent again, refuse it, and check that
// the app hears neither the refusal nor the open's end:
// 1. Open the stream for read and end the open, then open it for append and
//    answer the open, with its end lost in a cut.
// 2. Log in again, and check that the x2cli library sends the append open
//    again and a read reopen.
// 3. Release the append open, then refuse it with an error and an end under
//    its id.
// 4. Check that the x2cli library sends no frame for the release, the error
//    or the end.
// 5. Answer and end the read reopen, and check that a publish is refused why
//    7, read only, since the write role lapsed.
#[test]
fn a_released_open_ends_without_an_open_end() {
    let mut cli = Cli::start();
    cli.open(app_id(1), Openmode::read);
    cli.answer(app_id(1), false);
    cli.end(app_id(1));
    cli.open(app_id(2), Openmode::append);
    cli.answer(app_id(2), true);
    assert_eq!(cli.sent(UAOpenedMsg::TYPE).len(), 1);
    cli.lost();
    cli.login();
    let opens = cli.sent(UGOpenStreamMsg::TYPE);
    assert_eq!(opens.len(), 2, "the append open again, and a read reopen");
    let reopen = UGOpenStreamMsg::decode(&opens[1]).unwrap();
    assert_eq!(reopen.mode, Openmode::read);
    let ret = cli.x.close_open(app_id(2));
    assert_eq!(cli.took(ret), Ok(()));
    assert_eq!(cli.types(), Vec::<u32>::new());
    cli.gw(&GUErrorMsg {
        request_id: app_id(2),
        reason: Reason::Unauthorized,
        text: b"refused",
    });
    assert_eq!(cli.types(), Vec::<u32>::new());
    cli.end(app_id(2));
    assert_eq!(cli.types(), Vec::<u32>::new());
    cli.answer(reopen.request_id, false);
    assert_eq!(cli.sent(UAOpenedMsg::TYPE).len(), 1);
    cli.end(reopen.request_id);
    let ret = cli.x.publish(sid(), 0, &[]);
    assert_eq!(cli.took(ret), Err(Refusal { why: 7, seq: 0 }));
    assert_eq!(cli.types(), Vec::<u32>::new());
}

// Release an append open before it answers, and check that the close the x2cli
// library sends of the stream that the late answer opens is quiet:
// 1. Open the stream for append, and release the open while it is out.
// 2. Answer the open, and check that the x2cli library sends no frame.
// 3. End the open, and check that the x2cli library sends a close of the
//    stream and no event.
// 4. Answer the close, userreq, and check that the x2cli library sends no
//    frame.
#[test]
fn a_stream_only_a_released_open_answered_closes_quietly() {
    let mut cli = Cli::start();
    cli.open(app_id(1), Openmode::append);
    let ret = cli.x.close_open(app_id(1));
    assert_eq!(cli.took(ret), Ok(()));
    assert_eq!(cli.types(), Vec::<u32>::new());
    cli.answer(app_id(1), true);
    assert_eq!(cli.types(), Vec::<u32>::new());
    cli.end(app_id(1));
    assert_eq!(cli.types(), vec![UGCloseStreamMsg::TYPE]);
    cli.gw(&GUCloseStreamMsg {
        stream_id: handle(),
        reason: Closereason::userreq,
    });
    assert_eq!(cli.types(), Vec::<u32>::new());
}

// Call the x2cli library before its start, with ids and messages that belong
// to it, and on streams it does not hold, and check that each call returns its
// refusal and sends nothing:
// 1. Before the start, check that an open is refused why 1, and that a pause
//    of the input is taken.
// 2. Start and log in.  Check that an open under proc 0 is refused why 6, a
//    second open under a held id why 5, a publish on a stream no open answered
//    why 3 with the publish's seq, and a Send of a UGConnectMsg why 6.
// 3. Leave, and check that a sync is refused why 1.
#[test]
fn a_refused_call_returns_its_refusal_and_sends_nothing() {
    let mut cli = Cli::new();
    let ret = cli.x.open(app_id(1), b"s", Openmode::read, 0);
    assert_eq!(cli.took(ret), Err(Refusal { why: 1, seq: 0 }));
    assert_eq!(cli.x.read_pause(false), Ok(()));
    let ret = cli.x.start();
    assert_eq!(cli.took(ret), Ok(()));
    cli.login();
    let proc0 = RequestId {
        proc_id: ProcId { value: 0 },
        value: 1,
    };
    let ret = cli.x.open(proc0, b"s", Openmode::read, 0);
    assert_eq!(cli.took(ret), Err(Refusal { why: 6, seq: 0 }));
    cli.open(app_id(1), Openmode::read);
    let ret = cli.x.open(app_id(1), b"s", Openmode::read, 0);
    assert_eq!(cli.took(ret), Err(Refusal { why: 5, seq: 0 }));
    let ret = cli.x.publish(sid(), 7, &x2::raw_record(b"r"));
    assert_eq!(cli.took(ret), Err(Refusal { why: 3, seq: 7 }));
    let mut connect = Vec::new();
    UGConnectMsg::default().encode_into(&mut connect);
    let ret = cli.x.send(&connect);
    assert_eq!(cli.took(ret), Err(Refusal { why: 6, seq: 0 }));
    let ret = cli.x.leave();
    assert_eq!(cli.took(ret), Ok(()));
    assert!(cli.hangup);
    assert_eq!(cli.sent(UAEndedMsg::TYPE).len(), 1);
    let ret = cli.x.sync(sid());
    assert_eq!(cli.took(ret), Err(Refusal { why: 1, seq: 0 }));
    assert_eq!(cli.types(), Vec::<u32>::new());
}

// Publish three records, lose the connection, answer the write reopen at eof
// 1, and check that the x2cli library takes a publish at the reopen's eof and
// refuses one past it:
// 1. Open the stream for append, answer it at eof 0 and end it, and publish
//    records 0, 1 and 2.
// 2. Lose the connection and log in again, and check that the x2cli library
//    sends a write reopen.
// 3. Answer the reopen at eof 1, and check that UAOpenedMsg says eof 1 and
//    the write role under the app's open.
// 4. Publish at seqno 3, and check that it is refused why 8 with seq 3.
// 5. Publish at seqno 1, and check that it goes out as a Seqmsg at seqno 1.
#[test]
fn a_publish_after_a_reopen_goes_at_its_eof() {
    let mut cli = Cli::start();
    cli.open(app_id(1), Openmode::append);
    cli.answer(app_id(1), true);
    cli.end(app_id(1));
    let recs = [
        x2::raw_record(b"a"),
        x2::raw_record(b"b"),
        x2::raw_record(b"c"),
    ]
    .concat();
    let ret = cli.x.publish(sid(), 0, &recs);
    assert_eq!(cli.took(ret), Ok(()));
    assert_eq!(cli.sent(Seqmsg::TYPE).len(), 3);
    cli.lost();
    assert!(cli.dial);
    cli.login();
    let opens = cli.sent(UGOpenStreamMsg::TYPE);
    let reopen = UGOpenStreamMsg::decode(&opens[0]).unwrap();
    assert_ne!(reopen.mode, Openmode::read);
    cli.gw(&GUOpenStreamResponseMsg {
        request_id: reopen.request_id,
        stream_id: handle(),
        end_seq: 1,
        name: b"/s",
        ..GUOpenStreamResponseMsg::default()
    });
    let opened = cli.sent(UAOpenedMsg::TYPE);
    let opened = UAOpenedMsg::decode(&opened[0]).unwrap();
    assert_eq!(
        (opened.request_id, opened.eof, opened.reopen, opened.write),
        (app_id(1), 1, true, true)
    );
    let ret = cli.x.publish(sid(), 3, &x2::raw_record(b"d"));
    assert_eq!(cli.took(ret), Err(Refusal { why: 8, seq: 3 }));
    let ret = cli.x.publish(sid(), 1, &x2::raw_record(b"b"));
    assert_eq!(cli.took(ret), Ok(()));
    let sent = cli.sent(Seqmsg::TYPE);
    assert_eq!(sent.len(), 1);
    assert_eq!(Seqmsg::decode(&sent[0]).unwrap().seq.value, 1);
}

// Fail every dial of a rotation of two gateways with one retry and a backoff
// of a second, and check the dials the x2cli library orders and when:
// 1. Start at time 0, and fail the dials of gateway 0 and gateway 1, which
//    ends a pass.  Check that gateway 1 is dialed at once, and that the
//    second failure sends UAUnreachableMsg why 0 once.
// 2. Tick at 0.5 s, and check that no dial is ordered, since gateway 0 was
//    dialed less than a second before.
// 3. Tick at 1 s, and check that a dial is ordered.  Fail it and the next,
//    which spends the retry.
// 4. Check that the x2cli library ends with UAEndedMsg reason
//    Gateway_unreachable and orders no further dial.
#[test]
fn the_dials_keep_the_retry_budget_and_the_backoff() {
    let mut cli = Cli::with(Config {
        proc_id: ProcId { value: CLI_PROC },
        ngw: 2,
        conn_max_retry: 1,
        conn_backoff: 1_000_000_000,
        ..Config::default()
    });
    cli.tick(0);
    let ret = cli.x.start();
    cli.took(ret).unwrap();
    assert!(cli.dial);
    cli.dialed(false);
    assert!(cli.dial, "gateway 1 is dialed at once");
    assert_eq!(cli.sent(UAUnreachableMsg::TYPE).len(), 0);
    cli.dialed(false);
    assert!(!cli.dial, "gateway 0 waits for its backoff");
    let unreachable = cli.sent(UAUnreachableMsg::TYPE);
    assert_eq!(unreachable.len(), 1);
    assert_eq!(UAUnreachableMsg::decode(&unreachable[0]).unwrap().why, 0);
    cli.x.tick(500_000_000);
    cli.took(());
    assert!(!cli.dial);
    cli.tick(1);
    assert!(cli.dial);
    cli.dialed(false);
    assert!(cli.dial);
    cli.dialed(false);
    assert!(!cli.dial);
    assert_eq!(cli.sent(UAUnreachableMsg::TYPE).len(), 0);
    let ended = cli.sent(UAEndedMsg::TYPE);
    assert_eq!(
        UAEndedMsg::decode(&ended[0]).unwrap().reason,
        Reason::Gateway_unreachable
    );
    assert!(cli.x.ended());
}

// Answer the login unavailable, a valid credential the cluster admits no login
// for now, and check that the x2cli library takes it as a lost connection:
// 1. Start with one gateway, conn_max_retry 1 and a backoff of a second, and
//    answer the login unavailable.  Check the hangup and UADisconnectedMsg, and
//    no end.
// 2. Tick past the backoff, and check the dial.
// 3. Answer the login with success, and check UAAuthOkMsg.
// 4. Do it again with a second unavailable, and check that the pass spent the
//    budget: UAEndedMsg Gateway_unreachable, not Unauthorized.
#[test]
fn an_unavailable_login_is_a_lost_connection() {
    for last in [AuthStatus::success, AuthStatus::unavailable] {
        let mut cli = Cli::with(Config {
            proc_id: ProcId { value: CLI_PROC },
            ngw: 1,
            conn_max_retry: 1,
            conn_backoff: 1_000_000_000,
            ..Config::default()
        });
        cli.tick(1);
        let ret = cli.x.start();
        cli.took(ret).unwrap();
        assert!(cli.dial);
        let answer = |cli: &mut Cli, status: AuthStatus| {
            cli.dialed(true);
            cli.gw(&GUConnectMsg {
                signature: Signature {
                    signature: Client_Signature,
                },
                fsid: Uuid { value: [1; 16] },
                ..GUConnectMsg::default()
            });
            cli.gw(&GUAuthMsg {
                status,
                ..GUAuthMsg::default()
            });
        };
        answer(&mut cli, AuthStatus::unavailable);
        assert!(cli.hangup);
        assert_eq!(cli.sent(UADisconnectedMsg::TYPE).len(), 1);
        assert_eq!(cli.sent(UAEndedMsg::TYPE).len(), 0);
        assert!(!cli.x.ended());
        cli.tick(3);
        assert!(cli.dial);
        answer(&mut cli, last);
        if last == AuthStatus::success {
            assert_eq!(cli.sent(UAAuthOkMsg::TYPE).len(), 1);
        } else {
            let ended = cli.sent(UAEndedMsg::TYPE);
            assert_eq!(
                UAEndedMsg::decode(&ended[0]).unwrap().reason,
                Reason::Gateway_unreachable
            );
        }
    }
}

// Open a stream for read and for append, and check that each answer's
// UAOpenedMsg says the role of its open:
// 1. Open the stream for read, answer it and end it.
// 2. Check that UAOpenedMsg under the read open says no write role.
// 3. Open it for append, and answer it with the write handle.
// 4. Check that UAOpenedMsg under the append open says the write role.
#[test]
fn opened_says_the_role_of_its_open() {
    let mut cli = Cli::start();
    cli.open(app_id(1), Openmode::read);
    cli.answer(app_id(1), false);
    let opened = cli.sent(UAOpenedMsg::TYPE);
    let opened = UAOpenedMsg::decode(&opened[0]).unwrap();
    assert_eq!((opened.request_id, opened.write), (app_id(1), false));
    cli.end(app_id(1));
    cli.open(app_id(2), Openmode::append);
    cli.answer(app_id(2), true);
    let opened = cli.sent(UAOpenedMsg::TYPE);
    let opened = UAOpenedMsg::decode(&opened[0]).unwrap();
    assert_eq!((opened.request_id, opened.write), (app_id(2), true));
}

/// Name the cluster the gateway must announce, and check that an answer for
/// another cluster ends the library before the login goes out, as lib_x2cli
/// ends with cluster_mismatch:
/// 1. Set env prod and a token, dial, and answer the connect as cluster dev.
/// 2. Check that the library sends no login, ends, and names dev in mismatch.
/// 3. Do it again with an answer as prod, and check that the login goes out.
#[test]
fn login_goes_only_to_the_env_named() {
    for (announced, login) in [(&b"dev"[..], false), (&b"prod"[..], true)] {
        let mut cli = Cli::with(Config {
            proc_id: ProcId { value: CLI_PROC },
            ngw: 1,
            conn_max_retry: 6,
            token: b"tok".to_vec(),
            env: b"prod".to_vec(),
            ..Config::default()
        });
        let ret = cli.x.start();
        assert_eq!(cli.took(ret), Ok(()));
        cli.dialed(true);
        cli.gw(&GUConnectMsg {
            signature: Signature {
                signature: Client_Signature,
            },
            clustername: announced,
            ..GUConnectMsg::default()
        });
        assert_eq!(cli.sent(UGAuthMsg::TYPE).len(), usize::from(login));
        assert_eq!(cli.x.ended(), !login);
        let want = (!login).then(|| ("prod".to_string(), "dev".to_string()));
        assert_eq!(cli.x.mismatch(), want);
    }
}
