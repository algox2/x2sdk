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
// Source: rs/x2/src/client.rs
//

//! The app's side of the loop: the [`Client`] it makes requests through, the
//! [`Event`]s it handles, and the [`Handler`] trait that takes them.

use std::sync::Arc;
use std::sync::atomic::{AtomicUsize, Ordering};

use x2gen::ams::ProcId;
use x2gen::x2::{
    FetchFlags, MetricType, Openmode, RequestId, StreamId, UAAckedMsg, UAAppmsgMsg, UAAuthOkMsg,
    UAClosedMsg, UADisconnectedMsg, UAEndedMsg, UAFetchEndMsg, UAGapMsg, UAGwErrorMsg, UAGwMsg,
    UAOpenEndMsg, UAOpenedMsg, UAPubRoomMsg, UARecordsMsg, UARejectedMsg, UASyncEndMsg,
    UAUnreachableMsg, UAWriteEndMsg, Unit,
};

use crate::x2cli::{MetricId, Refusal, X2cli};

/// One event of the x2cli library, one of the UA messages of the x2cli
/// contract (txt/x2/x2cli.md), as the loop hands it to the app.  It borrows
/// from the loop's buffer, so it lives for the handler call.  The loop adds
/// what it knows of the transport to three of them, outside the contract: the
/// gateway address it dialed, host:port, and the socket's error text as
/// lib_x2cli prints it.  A connection over a shm pair has an empty address.
#[derive(Debug, Clone, Copy)]
pub enum Event<'a> {
    /// The connection logged in, the first time and after each reconnect.
    /// ADDR is the gateway the connection dialed.
    AuthOk { msg: UAAuthOkMsg<'a>, addr: &'a str },
    /// An open answered one stream; `reopen` says the open held it before.
    Opened(UAOpenedMsg<'a>),
    /// An open ended.
    OpenEnd(UAOpenEndMsg<'a>),
    /// A fetch delivered one record; [`crate::messages`] takes its messages.
    Records(UARecordsMsg<'a>),
    /// A range of the stream a fetch reads holds no record for its reader:
    /// retention freed it, or the reader may not read its keys.
    Gap(UAGapMsg),
    /// A fetch ended.
    FetchEnd(UAFetchEndMsg<'a>),
    /// A sync ended, answered or not.
    SyncEnd(UASyncEndMsg<'a>),
    /// The gateway ended the write role of an open.
    WriteEnd(UAWriteEndMsg<'a>),
    /// The app's close was answered, or the gateway preempted the stream.
    Closed(UAClosedMsg),
    /// A publish with an ack took its positions.
    Acked(UAAckedMsg),
    /// The gateway rejected a publish.
    Rejected(UARejectedMsg),
    /// Pubcredit has room again for a stream a publish was refused on.
    PubRoom(UAPubRoomMsg),
    /// A layout the app registered got its cluster type number, or a refusal
    /// that says why it has none; it comes once for each layout.
    Appmsg(UAAppmsgMsg<'a>),
    /// The gateway refused something.
    GwError(UAGwErrorMsg<'a>),
    /// A gateway message the x2cli library does not consume, whole.
    GwMsg(UAGwMsg<'a>),
    /// The connection that was up is gone; the x2cli library dials again.
    /// ADDR is the gateway the connection dialed, and ERROR the socket's
    /// error, empty when the gateway closed the connection or the client hung
    /// it up.
    Disconnected {
        msg: UADisconnectedMsg,
        addr: &'a str,
        error: &'a str,
    },
    /// Every gateway failed once and no login came yet; it comes once, and
    /// the dials go on.  ERROR is the socket's error of the last failure,
    /// empty when the gateway closed the connection.
    Unreachable {
        msg: UAUnreachableMsg,
        error: &'a str,
    },
    /// The x2cli library ended for good; `run` returns after this event.
    Ended(UAEndedMsg),
}

impl<'a> Event<'a> {
    /// Returns the event the UA frame FRAME carries, or None for a frame that
    /// is no event.  ADDR and ERROR are the loop's transport facts: the gateway
    /// address of the connection the event is about, and the socket's error
    /// text of the last failure.
    pub(crate) fn decode(frame: &'a [u8], addr: &'a str, error: &'a str) -> Option<Event<'a>> {
        let typ = u32::from_le_bytes(frame.get(..4)?.try_into().ok()?);
        Some(match typ {
            UAAuthOkMsg::TYPE => Event::AuthOk {
                msg: UAAuthOkMsg::decode(frame).ok()?,
                addr,
            },
            UAOpenedMsg::TYPE => Event::Opened(UAOpenedMsg::decode(frame).ok()?),
            UAOpenEndMsg::TYPE => Event::OpenEnd(UAOpenEndMsg::decode(frame).ok()?),
            UARecordsMsg::TYPE => Event::Records(UARecordsMsg::decode(frame).ok()?),
            UAGapMsg::TYPE => Event::Gap(UAGapMsg::decode(frame).ok()?),
            UAFetchEndMsg::TYPE => Event::FetchEnd(UAFetchEndMsg::decode(frame).ok()?),
            UASyncEndMsg::TYPE => Event::SyncEnd(UASyncEndMsg::decode(frame).ok()?),
            UAWriteEndMsg::TYPE => Event::WriteEnd(UAWriteEndMsg::decode(frame).ok()?),
            UAClosedMsg::TYPE => Event::Closed(UAClosedMsg::decode(frame).ok()?),
            UAAckedMsg::TYPE => Event::Acked(UAAckedMsg::decode(frame).ok()?),
            UARejectedMsg::TYPE => Event::Rejected(UARejectedMsg::decode(frame).ok()?),
            UAPubRoomMsg::TYPE => Event::PubRoom(UAPubRoomMsg::decode(frame).ok()?),
            UAAppmsgMsg::TYPE => Event::Appmsg(UAAppmsgMsg::decode(frame).ok()?),
            UAGwErrorMsg::TYPE => Event::GwError(UAGwErrorMsg::decode(frame).ok()?),
            UAGwMsg::TYPE => Event::GwMsg(UAGwMsg::decode(frame).ok()?),
            UADisconnectedMsg::TYPE => Event::Disconnected {
                msg: UADisconnectedMsg::decode(frame).ok()?,
                addr,
                error,
            },
            UAUnreachableMsg::TYPE => Event::Unreachable {
                msg: UAUnreachableMsg::decode(frame).ok()?,
                error,
            },
            UAEndedMsg::TYPE => Event::Ended(UAEndedMsg::decode(frame).ok()?),
            _ => return None,
        })
    }
}

/// The app's handler of the events.  The loop calls [`Handler::event`] once
/// per event, in the order the x2cli library produced them, on the loop's
/// thread.  The handler makes requests through CLIENT, and each returns at
/// once.  A handler runs to completion and never blocks: while it runs, the
/// loop reads nothing, sends no heartbeat and takes no other input.
pub trait Handler {
    /// Takes the event EV.
    fn event(&mut self, client: &mut Client, ev: Event<'_>);
}

/// The app's handle on the x2cli library, lent to every handler and input
/// function the loop calls.  Each request calls the x2cli library, which
/// either takes it, so its frames go out and its answer comes later as an
/// event, or refuses it and returns the [`Refusal`].  The events a request
/// causes reach the handler after the event being handled, in order.
pub struct Client {
    pub(crate) cli: X2cli,
    /// The proc id of the app's request ids, and the value of the next one.
    proc_id: ProcId,
    next_id: u64,
    /// Frames for the gateway that the loop has not handed to the writer.
    pub(crate) out: Vec<u8>,
    /// Bytes the writer holds and has not written.
    pub(crate) unsent: Arc<AtomicUsize>,
    /// The x2cli library ordered a hangup, or a dial, that the loop has not
    /// acted on.
    pub(crate) hangup: bool,
    pub(crate) dial: bool,
    /// Events, UA frames back to back, that the loop has not handed to the
    /// app.
    pub(crate) events: Vec<u8>,
    /// The failure the app ended the run with.
    pub(crate) failure: Option<crate::Error>,
}

impl Client {
    /// Returns a client of CLI, whose app's request ids carry PROC_ID.
    pub(crate) fn new(cli: X2cli, proc_id: ProcId) -> Client {
        Client {
            cli,
            proc_id,
            next_id: 1,
            out: Vec::new(),
            unsent: Arc::new(AtomicUsize::new(0)),
            hangup: false,
            dial: false,
            events: Vec::new(),
            failure: None,
        }
    }

    /// Moves what the last call of the x2cli library produced to where the
    /// loop takes it: the frames to the bytes for the gateway, the orders to
    /// their flags, and the events to the events for the app.  A hangup drops
    /// the bytes not yet handed to the writer, which belong to the connection
    /// it ends.
    pub(crate) fn absorb(&mut self) {
        let o = self.cli.output();
        append(&mut self.out, &mut o.gw);
        if std::mem::take(&mut o.hangup) {
            self.out.clear();
            self.hangup = true;
        }
        if std::mem::take(&mut o.dial) {
            self.dial = true;
        }
        append(&mut self.events, &mut o.events);
    }

    /// Returns the proc id that the app's request ids carry.
    pub fn proc_id(&self) -> ProcId {
        self.proc_id
    }

    /// Returns a request id no other request of this client holds: the
    /// client's proc id, and a value that counts from 1.
    pub fn request_id(&mut self) -> RequestId {
        let ret = RequestId {
            proc_id: self.proc_id,
            value: self.next_id,
        };
        self.next_id += 1;
        ret
    }

    /// Opens every stream NAME selects, in MODE (lane, append or read) under
    /// REPLICA (0 takes "A"), under the app's request id ID.  Each stream
    /// answers with `Opened`, and `OpenEnd` ends the open.  After a lost
    /// connection the x2cli library opens each held stream again, and
    /// `Opened` comes again with `reopen` set.
    pub fn open(
        &mut self,
        id: RequestId,
        name: impl AsRef<[u8]>,
        mode: Openmode,
        replica: u8,
    ) -> Result<(), Refusal> {
        let ret = self.cli.open(id, name.as_ref(), mode, replica);
        self.absorb();
        ret
    }

    /// Ends the open ID, which releases its hold on each of its streams.  A
    /// stream nothing else holds is closed, and `Closed` answers.
    pub fn close_open(&mut self, id: RequestId) -> Result<(), Refusal> {
        let ret = self.cli.close_open(id);
        self.absorb();
        ret
    }

    /// Reads positions [BEG, END) of SID, a stream, partition or lane id that
    /// `Opened` gave, with FLAGS, under the app's request id ID; an END of
    /// [`crate::TAIL`] follows the live tail.  Records arrive as `Records`,
    /// and `FetchEnd` ends the fetch.  The x2cli library carries the fetch
    /// across a lost connection from the position consumed.
    pub fn fetch(
        &mut self,
        id: RequestId,
        sid: StreamId,
        beg: u64,
        end: u64,
        flags: FetchFlags,
    ) -> Result<(), Refusal> {
        let ret = self.cli.fetch(id, sid, beg, end, flags);
        self.absorb();
        ret
    }

    /// Ends the fetch ID; `FetchEnd` follows, and an end sent at once carries
    /// TEXT.  An id that names no fetch ends a watch or a subscription the app
    /// sent with `send`.
    pub fn fetch_abort(&mut self, id: RequestId, text: &[u8]) -> Result<(), Refusal> {
        let ret = self.cli.fetch_abort(id, text);
        self.absorb();
        ret
    }

    /// Publishes the records of PAYLOAD, whole frames back to back such as
    /// [`crate::raw_record`] makes, on writer SID: record k at seqno SEQ + k.
    /// Pubcredit can stop it part way: the refusal, why 4, names the first
    /// record not sent, and `PubRoom` says when to publish from there.  A
    /// publish past the write role's next position is refused whole, why 8:
    /// the producer publishes again from the eof of the reopen's `Opened`.
    pub fn publish(&mut self, sid: StreamId, seq: u64, payload: &[u8]) -> Result<(), Refusal> {
        let ret = self.cli.publish(sid, seq, payload);
        self.absorb();
        ret
    }

    /// Publishes the messages of PAYLOAD on writer SID with an ack, under the
    /// app's request id ID: the gateway numbers them and answers `Acked` or
    /// `Rejected`.  The answer dies with a lost connection.
    pub fn publish_ack(
        &mut self,
        id: RequestId,
        sid: StreamId,
        payload: &[u8],
    ) -> Result<(), Refusal> {
        let ret = self.cli.publish_ack(id, sid, payload);
        self.absorb();
        ret
    }

    /// Asks where writer SID's stream ends once every record sent before is
    /// sequenced.  One `SyncEnd` ends the sync, across a lost connection too.
    pub fn sync(&mut self, sid: StreamId) -> Result<(), Refusal> {
        let ret = self.cli.sync(sid);
        self.absorb();
        ret
    }

    /// Closes stream SID.  `Closed` answers once its publishes are sequenced.
    pub fn close_stream(&mut self, sid: StreamId) -> Result<(), Refusal> {
        let ret = self.cli.close_stream(sid);
        self.absorb();
        ret
    }

    /// Sends MSG, one whole x2 frame, as it is: a query, a command, a watch,
    /// the watch rate, in-order delivery.  Answers come back as `GwMsg` and
    /// `GwError`.  State again on every `AuthOk` what belongs to the session.
    pub fn send(&mut self, msg: &[u8]) -> Result<(), Refusal> {
        let ret = self.cli.send(msg);
        self.absorb();
        ret
    }

    /// Registers TEXT, the canonical text of an openacr layout of one of the
    /// app's messages, such as the OPENACR constant of a message of the codec,
    /// which must already be on /sys/schema.  It returns at once, and `Appmsg`
    /// comes when the layout gets its cluster type number or a refusal.  From
    /// then on the client sends each message of the layout under the cluster's
    /// number, and hands the app each record under the app's own.  A publish of
    /// such a message is refused why 9 (`Refusal::why_unsettled`) until the
    /// layout has its number.
    pub fn appmsg_register(&mut self, text: &[u8]) -> Result<(), Refusal> {
        let ret = self.cli.appmsg_register(text);
        self.absorb();
        ret
    }

    /// Defines the metric NAME, `<client>.<name>`, of TYPE in UNIT, which the app
    /// publishes through its session at the gateway, and returns its handle; a
    /// name defined already returns its metric.  The gateway keeps it as
    /// `client.<principal>.<client>.<name>`, and the client restates the table on
    /// every login.  LABEL is the label tuple, empty to keep the metric off
    /// /metrics.  A refusal comes back as `GwError` under
    /// [`Client::metric_request_id`] ([`crate::x2cli::metric_id_q`]) and ends
    /// nothing.
    pub fn metric_def(
        &mut self,
        name: &[u8],
        typ: MetricType,
        unit: Unit,
        label: &[u8],
    ) -> MetricId {
        self.cli.metric_def(name, typ, unit, label)
    }

    /// Sets M to VALUE, counting one update, when it differs from M's value.
    /// The x2cli library's output is taken once the handler or input function
    /// that called this returns, so the values set meanwhile go out once.
    pub fn metric_set(&mut self, m: MetricId, value: u64) {
        self.cli.metric_set(m, value);
    }

    /// Sets M to VALUE with N updates in all.
    pub fn metric_set_n(&mut self, m: MetricId, value: u64, n: u64) {
        self.cli.metric_set_n(m, value, n);
    }

    /// Retires M.
    pub fn metric_undef(&mut self, m: MetricId) {
        self.cli.metric_undef(m);
    }

    /// Asks to hear that the gateway handled every metric message sent so far,
    /// refusals included; [`Client::metric_settled`] turns true once it did.  A
    /// process that ends after its last metric waits for it.
    pub fn metric_settle_ask(&mut self) {
        self.cli.metric_settle_ask();
    }

    /// Says whether the settle the app asked for is done.
    pub fn metric_settled(&self) -> bool {
        self.cli.metric_settled()
    }

    /// Returns the request id the definition of metric M goes out under, and a
    /// refusal of it comes back under.
    pub fn metric_request_id(&self, m: MetricId) -> RequestId {
        m.request_id(self.cli.proc_id())
    }

    /// Returns the cluster's type number of the outermost app message in MSG:
    /// its own type when that is a number of the cluster's range, the number
    /// the cluster gave it when the app registered its layout, or 0 when it is
    /// neither.
    pub fn appmsg_cluster_type(&self, msg: &[u8]) -> u32 {
        self.cli.appmsg_cluster_type(msg)
    }

    /// Holds the gateway's input while PAUSED, and releases it after: the loop
    /// stops reading the connection, and the gateway holds what follows.
    pub fn read_pause(&mut self, paused: bool) -> Result<(), Refusal> {
        let ret = self.cli.read_pause(paused);
        self.absorb();
        ret
    }

    /// Ends the x2cli library: the connection is hung up, `Ended` follows,
    /// and `run` returns Ok.
    pub fn leave(&mut self) -> Result<(), Refusal> {
        let ret = self.cli.leave();
        self.absorb();
        ret
    }

    /// Ends the run with the error ERR: the x2cli library leaves, and `run`
    /// returns ERR once `Ended` reached the handler.  The first failure wins.
    pub fn fail(&mut self, err: impl Into<Box<dyn std::error::Error + Send + Sync>>) {
        if self.failure.is_none() {
            self.failure = Some(crate::Error::App(err.into()));
        }
        let _ = self.leave();
    }

    /// Returns the bytes the client holds for the gateway and has not written
    /// to the connection yet.  No request waits for the connection, so a
    /// producer that publishes faster than the connection drains bounds what
    /// the client holds with this, as x2write gates its input on it.
    pub fn queued(&self) -> usize {
        self.out.len() + self.unsent.load(Ordering::Relaxed)
    }

    /// Returns true once the x2cli library has ended for good.
    pub fn ended(&self) -> bool {
        self.cli.ended()
    }
}

/// Moves the bytes of FROM to the end of TO, emptying FROM.  An empty TO takes
/// FROM's buffer whole, and gives FROM its own.
fn append(to: &mut Vec<u8>, from: &mut Vec<u8>) {
    if to.is_empty() {
        std::mem::swap(to, from);
    } else {
        to.extend_from_slice(from);
        from.clear();
    }
}
