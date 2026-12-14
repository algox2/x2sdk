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
// Source: rs/x2/src/x2cli.rs
//

//! The x2cli library: an x2 client as a state machine that holds no socket,
//! clock or thread.
//!
//! Everything reaches the x2cli library as a call.  The app's requests are
//! [`X2cli::open`], [`X2cli::publish`], [`X2cli::sync`] and the rest; the
//! loop's reports are [`X2cli::dialed`], [`X2cli::lost`], [`X2cli::bad_frame`]
//! and [`X2cli::tick`]; and [`X2cli::gateway`] takes each frame the gateway
//! sends.  A request the x2cli library will not carry returns its [`Refusal`],
//! and nothing of it goes out.
//!
//! Each call leaves what it produced in the [`Output`]: the frames for the
//! gateway, the orders to hang up and to dial, and the events for the app, the
//! UA messages of `x2`.  The loop takes the output after every call, through
//! [`X2cli::output`].  txt/x2/x2cli.md defines every call and event and the
//! rules the x2cli library keeps across them.  Each rule names the lib_x2cli call
//! it stands for, and the methods here carry the same names in their comments.
//!
//! The behavior is lib_x2cli's.  A held stream opened for writing is the client
//! half of a writer, and a carried fetch is a reader, which keeps its position
//! consumed across connections.  The producer half belongs to the app: it
//! numbers every record it publishes, and after a reopen it replays its records
//! from the eof that UAOpenedMsg reports.  The x2cli library keeps no copy of a
//! record it sent and never sends one again.
//!
//! The app picks the request id of each open, fetch and acked publish, and the
//! x2cli library puts it on the wire and on every event that answers it.  The
//! x2cli library's own requests, its reopens and closes, carry the proc id of
//! the [`Config`] and count up from 2^40, so they never meet an app id.
//!
//! A frame from the gateway that names nothing outstanding ends the x2cli
//! library with a protocol error (UAEndedMsg reason Protocol_error).

use x2gen::Encode;
use x2gen::algo::{SeqType, UnTime, Uuid};
use x2gen::ams::ProcId;
use x2gen::x2::{
    AuthStatus, Closereason, FetchFlags, GUAckMsg, GUAuthMsg, GUCloseStreamMsg, GUConnectMsg,
    GUEndRequestMsg, GUErrorMsg, GUOpenStreamResponseMsg, GUPubcreditMsg, GUSyncMsg,
    GapMsg as GUGapMsg, HbMsg, Openmode, Reason, RequestId, Seqmsg, StreamId, Txnmsg, UGAuthMsg,
    UGCloseStreamMsg, UGConnectMsg, UGEndRequestMsg, UGFetchMsg, UGOpenStreamMsg, UGPubMsg,
    UGPubcreditMsg, UGSyncMsg,
};
use x2gen::x2::{EventTimeMsg, GUCmdOutputMsg, GUQueryRecMsg, HeadersMsg, KeyedMsg, UGCmdMsg};
use x2gen::x2::{
    MetricType, SchemaId, UAAppmsgMsg, UGDefMetricMsg, UGPubMetricMsg, UGUndefMetricMsg, Unit,
};
use x2gen::x2::{
    UAAckedMsg, UAAuthOkMsg, UAClosedMsg, UADisconnectedMsg, UAEndedMsg, UAFetchEndMsg, UAGapMsg,
    UAGwErrorMsg, UAGwMsg, UAOpenEndMsg, UAOpenedMsg, UAPubRoomMsg, UARecordsMsg, UARejectedMsg,
    UASyncEndMsg, UAUnreachableMsg, UAWriteEndMsg,
};
use x2gen::x2db::Appmsg as AppmsgRow;

use crate::streamid::{SEQ_NONE, axis_seq, part_of, stream_of};

use std::borrow::Cow;
use std::collections::{BTreeMap, HashMap};

/// The revision of the x2cli library contract (txt/x2/x2cli.md) that this x2cli
/// library keeps.
pub const CONTRACT: u32 = 10;

/// A request the x2cli library would not carry, as a call returns it: the
/// generated x2.Refusal.  Its `why` is one of the `Refusal::why_*` constants,
/// which `Refusal::why_print` names.
pub use x2gen::x2::Refusal;

/// The first value of the x2cli library's own request ids (lib_x2cli's
/// NextLibRequestId).  The app keeps its ids below it.
const CLI_ID_BASE: u64 = 1 << 40;

/// The first request id value of a metric definition, 2 * 2^40: a metric's
/// definition goes out under this plus the metric's index, in the range
/// [2 * 2^40, 3 * 2^40) that the x2cli library's own ids never reach.
pub const METRIC_ID_BASE: u64 = 2 << 40;

/// The request id value of the metric settle request, far above any metric's
/// index.
const METRIC_SETTLE_ID: u64 = METRIC_ID_BASE + (1 << 39);

/// Says whether ID names a metric definition, live or retired: its value lies
/// in [2 * 2^40, 3 * 2^40).  A gateway that refuses a definition answers
/// UAGwErrorMsg under such an id, which ends neither the client nor its
/// checkpoint, and which the app tells from its own errors by this.
pub fn metric_id_q(id: RequestId) -> bool {
    id.value >= METRIC_ID_BASE && id.value < METRIC_ID_BASE + (1 << 40)
}

/// The handle of a metric the app defined (`X2cli::metric_def`): the index the
/// session knows it by, which is never given to a second metric.  The request id
/// of its definition is [`MetricId::request_id`].
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct MetricId(pub u32);

impl MetricId {
    /// Returns the request id the metric's definition goes out under, and a
    /// refusal of it comes back under, for the x2cli library whose requests
    /// carry PROC_ID.
    pub fn request_id(self, proc_id: ProcId) -> RequestId {
        RequestId {
            proc_id,
            value: METRIC_ID_BASE + u64::from(self.0),
        }
    }
}

/// One metric of the app (lib_x2cli's FMetric).
#[derive(Debug, Clone)]
struct MetricReg {
    index: u32,
    name: Vec<u8>,
    typ: MetricType,
    unit: Unit,
    label: Vec<u8>,
    value: u64,
    n: u64,
    /// The main connection's session holds the definition.
    def_sent: bool,
    /// The metric is on the send list.
    queued: bool,
}

/// The heartbeat period, the silence that drops a connection before the
/// gateway grants a deadline (the native framing's default), and the gap
/// between two ticks past which the x2cli library stops counting silence, in
/// ns.
const HB_EVERY: u64 = 1_000_000_000;
const SILENCE: u64 = 10_000_000_000;
const TICK_GAP: u64 = 2_000_000_000;

/// The replica tag an open carries when the app names none.
const REPLICA_DEFAULT: u8 = b'A';

/// The settings the x2cli library is made with, which replace lib_x2cli's
/// Init and its Cmdline fields.
#[derive(Debug, Clone, Default)]
pub struct Config {
    /// The proc id of the x2cli library's own request ids, and the src of each
    /// Seqmsg.
    pub proc_id: ProcId,
    /// The gateways the loop dials in turn; 0 reads as 1.
    pub ngw: u32,
    /// Ask for heartbeats.
    pub hb: bool,
    /// The idle-drop deadline to ask for, in seconds; 0 keeps the gateway's.
    pub hbtimeout: u32,
    /// Ask for pubcredit, and count publishes against it.
    pub pubcredit: bool,
    /// Passes over the rotation per outage.
    pub conn_max_retry: u32,
    /// The least time between two dials of one gateway, in ns.
    pub conn_backoff: u64,
    /// The time a dial has to answer, in ns; 0 waits forever.
    pub conn_timeout: u64,
    /// The filesystem the cluster must name; zero takes the first one a
    /// gateway names.
    pub fsid: [u8; 16],
    /// The bearer token; empty logs in with no credentials.
    pub token: Vec<u8>,
    /// The cluster a connect answer must name before the login goes out;
    /// empty checks none.
    pub env: Vec<u8>,
}

/// What the calls since the loop last took the output produced.  Within one
/// call the frames for the gateway come first, then the hangup, then the dial:
/// a frame goes out only on a logged-in connection, a hangup ends that
/// connection, and the next connection carries frames only after the call that
/// reports its dial.  So the loop takes the output after every call, writes the
/// frames, hangs up, dials, and hands the events to the app, in that order.
#[derive(Debug, Clone, Default)]
pub struct Output {
    /// The frames for the gateway on the current connection, back to back.
    pub gw: Vec<u8>,
    /// Hang up the connection, or the dial in flight (lib_x2cli retires the
    /// connection).
    pub hangup: bool,
    /// Dial the gateway after the one dialed last (DialSocket).
    pub dial: bool,
    /// The events for the app, UA frames back to back, in the order produced.
    pub events: Vec<u8>,
}

/// Where the x2cli library is with the one connection it holds at a time.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Phase {
    /// No start yet.
    Idle,
    /// The next gateway's backoff has not run out; a tick dials it.
    Waiting,
    /// A dial is out, and its report has not come back.
    Dialing,
    /// UGConnectMsg is out, and GUConnectMsg has not come back.
    Connecting,
    /// UGAuthMsg is out, and GUAuthMsg has not come back.
    Authing,
    /// Logged in: the app's requests go out.
    Up,
    /// The x2cli library ended for good and refuses every request.
    Ended,
}

/// What GUConnectMsg told the x2cli library, which UAAuthOkMsg carries to the
/// app.
#[derive(Debug, Clone)]
struct Granted {
    acklevel: u8,
    hbtimeout: u32,
    clustername: Vec<u8>,
}

/// An open the app made (lib_x2cli's OpenStream).
#[derive(Debug, Clone)]
struct Open {
    id: RequestId,
    name: Vec<u8>,
    mode: Openmode,
    replica: u8,
    /// The open is out on the current connection, and its end has not come.
    out: bool,
    /// The gateway ended the open, so no lost connection sends it again.
    ended: bool,
    /// The app closed the open before its end: what it answers is closed, and
    /// its end is dropped (CloseOpen).
    closing: bool,
    /// The streams it answered on the current connection, which its end
    /// settles.
    answered: Vec<StreamId>,
}
/// A stream the x2cli library holds: answered by an open, and neither closed by
/// the app nor by the gateway.  Every open that the gateway answered with the
/// stream holds it through its own role, and an owed close holds it through
/// every role the x2cli library holds until the close is answered.  The x2cli
/// library holds a read role and a write role on it, as the gateway holds one
/// of each per session. A stream nothing holds waits for the opens still out on
/// the connection, any of which may select it again, and is closed when none
/// is.
#[derive(Debug, Clone)]
struct Stream {
    /// The id the app names it by, UAOpenedMsg.stream_id: the answer's id, with
    /// the lane taken off when it has a stream axis (HandleStream).
    key: StreamId,
    /// The opens that hold the stream, in the order they were answered.
    holders: Vec<RequestId>,
    /// The x2cli library holds the write role, live or to be reopened: a lane
    /// or append open answered it.
    write: bool,
    /// The x2cli library holds the read role, live or to be reopened: a read
    /// open answered it.
    read: bool,
    /// The mode and replica of the first write open that granted the write
    /// role, which a reopen that only the owed close needs takes.
    wmode: Openmode,
    wreplica: u8,
    /// The write handle from the last write answer; the read answer's id
    /// while the x2cli library holds no write role.
    handle: StreamId,
    /// The write role's next position: the eof of the answer that granted it,
    /// past every record published since.  A publish that starts past it
    /// would leave a gap, so the x2cli library refuses it.
    next: u64,
    /// The name the gateway resolved, which a reopen names.
    name: Vec<u8>,
    /// The read role is open on the current connection.
    live: bool,
    /// The write role is open on the current connection.
    wlive: bool,
    /// The gateway holds the stream open for the session on the current
    /// connection: an answer for it came, and no close of it was answered.
    /// The roles alone do not tell this, since an answer to a released open
    /// or to a reopen nothing needs opens the stream and grants no role.
    gk: bool,
    /// A sync was accepted and its GUSyncMsg has not come.
    sync_owed: bool,
    /// The owed sync is out on the current connection.
    sync_out: bool,
    /// The order the owed sync went out in, among the syncs out on the
    /// connection, so a refusal is spent on the oldest.
    sync_at: u64,
    /// A close was accepted and its userreq answer has not come.
    close_owed: bool,
    /// The owed close is out on the current connection.
    close_out: bool,
    /// The roles the owed close holds the stream through: those the x2cli
    /// library held when the app closed it, and every role granted since.
    cread: bool,
    cwrite: bool,
    /// The latest of the events that remove holds came from the gateway: a
    /// gateway close or a refused reopen, so the x2cli library's own close of
    /// the stream is quiet, since the app did not ask for it.  The app's latest
    /// release or CloseStream makes the close told, and sending the app's close
    /// answers that act, so a close after it is quiet again.  A stream that
    /// only a released open's answer opened starts quiet, since the app never
    /// held it.
    quiet: bool,
    /// The x2cli library's reopens of the read role [0] and the write role [1]
    /// out, and of those the ones the gateway has not refused.
    reopen_out: [u32; 2],
    reopen_live: [u32; 2],
    /// Listed in X2cli::unsettled, and in X2cli::waiting.
    unsettled: bool,
    waiting: bool,
    /// The count of streams first held before it, which tells it from a
    /// stream held earlier under the same key.
    serial: u64,
}

/// A fetch the app made (lib_x2cli's Fetch): the model's reader.
#[derive(Debug, Clone)]
struct Fetch {
    id: RequestId,
    /// The stream, partition or lane id it reads.
    sid: StreamId,
    /// The position consumed, the model's rnext.
    pos: u64,
    /// The end of the range, exclusive.
    end: u64,
    flags: FetchFlags,
    /// UGFetchMsg is out on the current connection.
    out: bool,
    /// UGEndRequestMsg is out for it (FetchAbort), with this text.
    abort: Option<Vec<u8>>,
}

/// A fetch the x2cli library ended to the app while it was out on the
/// connection, whose ends from the gateway the x2cli library drops: its own end
/// (an error, or an end with retcode 0) and then the abort's answer, or the
/// abort ending it live with retcode 1 alone.
#[derive(Debug, Clone, Copy)]
struct Dead {
    id: RequestId,
    /// Its own end arrived, so the next end is the abort's answer.
    own: bool,
}

/// A reopen the x2cli library sent of one held stream (SendReopen).
#[derive(Debug, Clone)]
struct Reopen {
    /// The stream it reopens, by its key and its serial: a stream the x2cli
    /// library forgot while the reopen was out may be held again under the same
    /// key, and the reopen is not that stream's.
    key: StreamId,
    serial: u64,
    /// The reopen restores the write role; otherwise the read role.
    write: bool,
    /// The gateway answered the stream.
    answered: bool,
    /// The gateway sent a GUErrorMsg under its id, a refusal or a timeout.
    heard: bool,
    /// The gateway refused it with GUErrorMsg; its end settles the refusal.
    refused: bool,
    /// The refusal's reason and text, which the owed sync's end carries.
    reason: Reason,
    text: Vec<u8>,
}

/// The pubcredit the gateway granted on one partition of the connection.
#[derive(Debug, Clone, Copy)]
struct Grant {
    part: u64,
    /// The count the connection may reach; it never falls.
    limit: u64,
    /// The first limit, which a publish larger than it passes regardless.
    window: u64,
    /// The wire bytes published there on this connection.
    count: u64,
    /// The limit the count was last reported at, so one report goes per limit.
    asked: Option<u64>,
}

/// What an answer does for the role it is for.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Answers {
    /// It grants the role, and opens it on the connection.
    Role,
    /// It opens the role on the connection when the x2cli library still holds
    /// it, as a released open's answer does.
    Kept,
    /// It grants nothing, as a reopen's answer that nothing holds the role for.
    Nothing,
}

/// Returns a refusal for WHY, a `Refusal::why_*` constant, that names no
/// record.
fn refuse(why: u8) -> Refusal {
    Refusal { why, seq: 0 }
}

/// A frame from the gateway that the x2cli library cannot accept, which ends
/// the x2cli library.
struct ProtocolError;

/// The x2cli library.  Make one with [`X2cli::new`], call it, and take what
/// each call produced with [`X2cli::output`].
#[derive(Debug, Clone)]
pub struct X2cli {
    cfg: Config,
    /// The gateways of the rotation, at least 1.
    ngw: usize,
    phase: Phase,
    /// What the calls produced since the loop last took it.
    out: Output,
    /// The time of the last tick, ns.
    now: u64,
    /// A tick has started the clock.
    clock: bool,
    /// The gateway of the rotation the current or next dial is for.
    gw: usize,
    /// When each gateway of the rotation was last dialed.
    dialed_at: Vec<Option<u64>>,
    /// Gateways tried in the current pass, and passes spent this outage.
    ntried: usize,
    nspent: u32,
    /// Failed dials and lost links before the first login, which
    /// UAUnreachableMsg reports once they reach the rotation's size; None after
    /// the first login.
    nfail: Option<usize>,
    /// The fsid every connect answer must name; zero until one is learned.
    fsid: [u8; 16],
    granted: Granted,
    /// The cluster a connect answer named when it was not `cfg.env`, which
    /// ended the x2cli library (`mismatch`).
    announced: Option<Vec<u8>>,
    /// The gateway agreed to heartbeats on the current connection.
    hb_on: bool,
    /// The silence deadline the gateway granted the current connection
    /// (GUConnectMsg.hbtimeout), in seconds; 0 before the connect answer.
    hbtimeout: u32,
    /// Watched silence of the current connection, ns.
    silent: u64,
    /// When the x2cli library last sent a heartbeat, ns.
    last_hb: u64,
    /// The app holds the gateway's input (ReadPause).
    paused: bool,
    /// The value of the x2cli library's next request id.
    next_id: u64,
    opens: Vec<Open>,
    /// Held streams, in the order they were first answered.
    streams: Vec<Stream>,
    fetches: Vec<Fetch>,
    /// Streams first held so far (Stream::serial).
    nserial: u64,
    /// The reopens out, by the value of their id, which orders them as
    /// they were sent.
    reopens: BTreeMap<u64, Reopen>,
    /// The index of each open by its id, of each held stream by its key, and
    /// of each fetch by the stream id it reads (one per id), rebuilt when one
    /// leaves its vector (reindex): a reopen's answer and end look them up,
    /// and a scan per lookup would cost a reconnect the square of the streams
    /// held.
    open_at: HashMap<(u32, u64), usize>,
    stream_at: HashMap<u64, usize>,
    fetch_at: HashMap<u64, usize>,
    /// App opens the gateway has not ended that ask for the read role [0] or
    /// the write role [1]: each could answer any stream in that role.
    nanswer: [usize; 2],
    grants: Vec<Grant>,
    /// Streams a publish was refused on for room, in the order marked.
    room: Vec<StreamId>,
    /// Closes out on the connection for streams the x2cli library no longer
    /// holds, oldest first, each marked told when its userreq answer reaches
    /// the app and quiet when the answer is counted and dropped.
    stray_closes: Vec<(StreamId, bool)>,
    /// Syncs out on the connection whose write role ended, oldest first.
    stray_syncs: Vec<StreamId>,
    /// Streams whose holds, roles or answerers changed since the last settle
    /// (touch), a reopen the gateway refused among them, which the next end
    /// of an open or reopen settles (settle_touched).
    unsettled: Vec<StreamId>,
    /// Streams a settle left waiting only because an app open the gateway has
    /// not ended could answer them: the end of the last open of a role
    /// settles them again.
    waiting: Vec<StreamId>,
    /// The count of syncs sent, which orders the owed syncs out.
    nsync: u64,
    /// Fetches the x2cli library ended to the app while they were out.
    dead: Vec<Dead>,
    /// Fetches whose abort crossed their end: one more end comes, retcode 0.
    withheld: Vec<RequestId>,
    /// The layouts the app registered, in the order it registered them.
    appmsgs: Vec<AppmsgReg>,
    /// The app's metrics in the order it defined them, the index the next one
    /// takes, the ones owed to the session in the order they became owed, and
    /// whether the main connection's session holds the table.
    metrics: Vec<MetricReg>,
    metric_top: u32,
    metric_send: Vec<u32>,
    metric_up: bool,
    /// The app asked to settle, the request went out on this session, and the
    /// gateway answered it; the app asked again while the request was in
    /// flight, so another one follows its answer.
    metric_settle_owed: bool,
    metric_settle_out: bool,
    metric_settle_done: bool,
    metric_settle_again: bool,
}

/// A layout the app registered (lib_x2cli's FAppmsg): its id, the app's own type
/// number of its message, and the cluster's number once the office gives one,
/// or the refusal that says why it has none.  A layout with neither is asked
/// for under ASK, a request id of the x2cli library's, while the ask is out.
#[derive(Debug, Clone)]
struct AppmsgReg {
    id: [u8; 16],
    local_type: u32,
    ctype: String,
    typ: u32,
    error: String,
    /// The first stderr line of the ask; the refusal when no row answers.
    refusal: String,
    ask: Option<RequestId>,
}

impl AppmsgReg {
    /// Says whether the layout has a number or a refusal.
    fn settled(&self) -> bool {
        self.typ != 0 || !self.error.is_empty()
    }
}

/// Returns the frame at the head of BUF, and None when BUF does not start with
/// a whole frame.
fn head_frame(buf: &[u8]) -> Option<&[u8]> {
    if buf.len() < 8 {
        return None;
    }
    let n = u32::from_le_bytes([buf[4], buf[5], buf[6], buf[7]]) as usize;
    (n >= 8 && n <= buf.len()).then(|| &buf[..n])
}

/// Returns the offset in MSG of the one message the X2 wrapper at its head
/// carries -- the payload of a keyed message, of an event-time message or of a
/// headers message -- and None when MSG is no wrapper, or carries none
/// (lib_x2cli's UnwrapMsg).  The payload is the last member of each wrapper, so
/// it ends where the wrapper does.
fn unwrap_at(msg: &[u8]) -> Option<usize> {
    let frame = head_frame(msg)?;
    let payload = match frame_type(frame) {
        KeyedMsg::TYPE => KeyedMsg::decode(frame).ok()?.payload,
        EventTimeMsg::TYPE => EventTimeMsg::decode(frame).ok()?.payload,
        HeadersMsg::TYPE => HeadersMsg::decode(frame).ok()?.payload,
        _ => return None,
    };
    head_frame(payload)?;
    Some(frame.len() - payload.len())
}

/// Returns the offset in MSG of the outermost app message it carries: the
/// message inside its X2 wrappers, or 0 when it wraps nothing.
fn outermost_at(msg: &[u8]) -> usize {
    let mut at = 0;
    while let Some(inner) = unwrap_at(&msg[at..]) {
        at += inner;
    }
    at
}

/// Appends the wire form of MSG, a frame for the gateway, to OUT.
fn send<M: Encode>(out: &mut Output, msg: &M) {
    msg.encode_into(&mut out.gw);
}

/// Appends MSG, an event for the app, to OUT.
fn tell<M: Encode>(out: &mut Output, msg: &M) {
    msg.encode_into(&mut out.events);
}
/// Returns the type word of the frame at the head of FRAME.
fn frame_type(frame: &[u8]) -> u32 {
    u32::from_le_bytes([frame[0], frame[1], frame[2], frame[3]])
}

/// Returns the frames back to back in BUF, or None when one of them does not
/// fit.
fn split_frames(buf: &[u8]) -> Option<Vec<&[u8]>> {
    let mut ret = Vec::new();
    let mut pos = 0;
    while pos < buf.len() {
        if buf.len() - pos < 8 {
            return None;
        }
        let n =
            u32::from_le_bytes([buf[pos + 4], buf[pos + 5], buf[pos + 6], buf[pos + 7]]) as usize;
        if n < 8 || n > buf.len() - pos {
            return None;
        }
        ret.push(&buf[pos..pos + n]);
        pos += n;
    }
    Some(ret)
}

/// Returns the id the app names the stream of answer id ID by (HandleStream):
/// an id with a stream axis loses its lane, so a write handle becomes the
/// stream's id; a partition or lane id stays as the gateway answered it.
fn key_of(id: StreamId) -> StreamId {
    if id.stream() == StreamId::default().stream() {
        id
    } else {
        stream_of(id)
    }
}

/// Returns true when the app's request id ID is one the x2cli library refuses
/// as reserved: proc 0, which the gateway's default id carries, or a value at
/// or above 2^40, where the x2cli library's own ids count.
fn reserved_id(id: RequestId) -> bool {
    id.proc_id.value == 0 || id.value >= CLI_ID_BASE
}

/// Returns the key the indexes take request id ID by.
fn id_key(id: RequestId) -> (u32, u64) {
    (id.proc_id.value, id.value)
}

/// Returns true when the gateway's id ID names the stream KEY: the same id, or
/// one with a lane that KEY lacks.
fn names(key: StreamId, id: StreamId) -> bool {
    key == id || key == stream_of(id)
}

/// Returns true when the x2cli library sends messages of type TYP itself, so a
/// Send may not carry one.
fn reserved_type(typ: u32) -> bool {
    [
        UGConnectMsg::TYPE,
        UGAuthMsg::TYPE,
        HbMsg::TYPE,
        UGOpenStreamMsg::TYPE,
        UGCloseStreamMsg::TYPE,
        UGPubMsg::TYPE,
        Seqmsg::TYPE,
        UGSyncMsg::TYPE,
        UGPubcreditMsg::TYPE,
        UGFetchMsg::TYPE,
        UGEndRequestMsg::TYPE,
    ]
    .contains(&typ)
}

impl X2cli {
    /// Returns an x2cli library made with CFG.  It is idle until
    /// [`X2cli::start`].
    pub fn new(cfg: Config) -> X2cli {
        let ngw = (cfg.ngw as usize).max(1);
        let fsid = cfg.fsid;
        X2cli {
            cfg,
            ngw,
            phase: Phase::Idle,
            out: Output::default(),
            now: 0,
            clock: false,
            gw: 0,
            dialed_at: vec![None; ngw],
            ntried: 0,
            nspent: 0,
            nfail: Some(0),
            fsid,
            granted: Granted {
                acklevel: 0,
                hbtimeout: 0,
                clustername: Vec::new(),
            },
            announced: None,
            hb_on: false,
            hbtimeout: 0,
            silent: 0,
            last_hb: 0,
            paused: false,
            next_id: CLI_ID_BASE,
            opens: Vec::new(),
            streams: Vec::new(),
            fetches: Vec::new(),
            nserial: 0,
            reopens: BTreeMap::new(),
            open_at: HashMap::new(),
            stream_at: HashMap::new(),
            fetch_at: HashMap::new(),
            nanswer: [0; 2],
            grants: Vec::new(),
            room: Vec::new(),
            stray_closes: Vec::new(),
            stray_syncs: Vec::new(),
            unsettled: Vec::new(),
            waiting: Vec::new(),
            nsync: 0,
            dead: Vec::new(),
            withheld: Vec::new(),
            appmsgs: Vec::new(),
            metrics: Vec::new(),
            metric_top: 0,
            metric_send: Vec::new(),
            metric_up: false,
            metric_settle_owed: false,
            metric_settle_out: false,
            metric_settle_done: false,
            metric_settle_again: false,
        }
    }

    /// Returns what the calls produced since the loop last took it.  The loop
    /// takes it after every call: it moves the frames to the connection, acts
    /// on the hangup and the dial, and hands the events to the app, emptying
    /// each as it goes.
    pub fn output(&mut self) -> &mut Output {
        self.metric_flush();
        &mut self.out
    }

    /// Returns true once the x2cli library has ended for good (UAEndedMsg).
    pub fn ended(&self) -> bool {
        self.phase == Phase::Ended
    }

    /// Returns the config's env and the cluster a connect answer named when it
    /// was not that env, which ended the x2cli library, or None when no answer
    /// did.
    pub fn mismatch(&self) -> Option<(String, String)> {
        self.announced.as_ref().map(|a| {
            (
                String::from_utf8_lossy(&self.cfg.env).into_owned(),
                String::from_utf8_lossy(a).into_owned(),
            )
        })
    }

    /// Runs F on the x2cli library with the output it appends to, and returns
    /// what F returns.
    fn with_out<T>(&mut self, f: impl FnOnce(&mut X2cli, &mut Output) -> T) -> T {
        let mut out = std::mem::take(&mut self.out);
        let ret = f(self, &mut out);
        self.out = out;
        ret
    }

    /// Refuses a request, why 1, before the start and after the end.
    fn running(&self) -> Result<(), Refusal> {
        if matches!(self.phase, Phase::Idle | Phase::Ended) {
            return Err(refuse(Refusal::why_not_running));
        }
        Ok(())
    }

    // ------------------------------------------------------------------------
    // The app's requests.

    /// Start (BeginConnect): starts the x2cli library, which orders a dial of
    /// gateway 0 of the loop's rotation.  A start of a running x2cli library
    /// does nothing; one after the end is refused why 1.
    pub fn start(&mut self) -> Result<(), Refusal> {
        match self.phase {
            Phase::Idle => {
                self.with_out(|x, out| x.begin(out));
                Ok(())
            }
            Phase::Ended => Err(refuse(Refusal::why_not_running)),
            _ => Ok(()),
        }
    }

    /// Open (OpenStream): opens every stream NAME selects, in MODE and REPLICA
    /// (0 takes "A"), under the app's request id ID.  The open goes out now
    /// when the connection is logged in, and at the next login otherwise.  Its
    /// answers reach the app as UAOpenedMsg and UAGwErrorMsg, and UAOpenEndMsg
    /// ends it.
    pub fn open(
        &mut self,
        id: RequestId,
        name: &[u8],
        mode: Openmode,
        replica: u8,
    ) -> Result<(), Refusal> {
        self.running()?;
        self.with_out(|x, out| x.app_open(id, name, mode, replica, out))
    }

    /// CloseOpen: ends the app's open ID, which releases its hold on each of
    /// its streams.
    pub fn close_open(&mut self, id: RequestId) -> Result<(), Refusal> {
        self.running()?;
        self.with_out(|x, out| x.app_close_open(id, out))
    }

    /// Fetch: reads the positions [BEG, END) of the held stream, partition or
    /// lane SID under the app's request id ID, with FLAGS.  An END of 2^64-1
    /// reads the live tail.
    pub fn fetch(
        &mut self,
        id: RequestId,
        sid: StreamId,
        beg: u64,
        end: u64,
        flags: FetchFlags,
    ) -> Result<(), Refusal> {
        self.running()?;
        self.with_out(|x, out| x.app_fetch(id, sid, beg, end, flags, out))
    }

    /// FetchAbort: ends the app's fetch ID, and an end it sends carries TEXT.
    pub fn fetch_abort(&mut self, id: RequestId, text: &[u8]) -> Result<(), Refusal> {
        self.running()?;
        self.with_out(|x, out| x.app_fetch_abort(id, text, out))
    }

    /// Publish (PublishSeqmsg, per record): publishes the records in PAYLOAD,
    /// whole frames back to back, on held writer SID, record k at seqno SEQ +
    /// k.  Pubcredit can stop it part way, and the refusal's seq names the
    /// first record that did not go out.
    pub fn publish(&mut self, sid: StreamId, seq: u64, payload: &[u8]) -> Result<(), Refusal> {
        self.running().map_err(|r| Refusal { seq, ..r })?;
        self.with_out(|x, out| x.app_publish(sid, seq, payload, out))
    }

    /// PublishAck (PubWrite of a UGPubMsg): publishes the messages in PAYLOAD
    /// on held writer SID with an ack, under the app's request id ID.
    pub fn publish_ack(
        &mut self,
        id: RequestId,
        sid: StreamId,
        payload: &[u8],
    ) -> Result<(), Refusal> {
        self.running()?;
        self.with_out(|x, out| x.app_publish_ack(id, sid, payload, out))
    }

    /// AppmsgRegister: registers TEXT, the canonical text of an openacr layout
    /// of one of the app's messages, and returns at once.  The x2cli library
    /// asks the office for the layout's number once the connection is logged
    /// in, and the app hears UAAppmsgMsg when the layout gets its number or a
    /// refusal.  The layout must already be on /sys/schema.  Registering a
    /// layout again asks nothing more, unless the office refused it: the
    /// registration then asks again, and the app hears a second UAAppmsgMsg,
    /// since an office's refusal can be a timeout, or end once an operator
    /// stores the layout or grants the capability.  A layout of a type number
    /// outside the app's numbers, and a second layout of a type number the app
    /// registered already, are refused at once and for good, through
    /// UAAppmsgMsg.  The call is
    /// refused why 1 before the start and after the end, and why 3 when TEXT
    /// starts with no gendb.msg row.  A publish of a registered layout's message
    /// is refused why 9 until the layout has its number.
    pub fn appmsg_register(&mut self, text: &[u8]) -> Result<(), Refusal> {
        self.running()?;
        self.with_out(|x, out| x.app_appmsg_register(text, out))
    }

    /// AppmsgClusterType: returns the cluster's type number of the outermost app
    /// message in MSG: its own type when that is a number of the cluster's
    /// range, the number the office gave it when the app registered its layout,
    /// or 0 when it is neither.
    pub fn appmsg_cluster_type(&self, msg: &[u8]) -> u32 {
        let at = outermost_at(msg);
        let Some(leaf) = head_frame(&msg[at..]) else {
            return 0;
        };
        let typ = frame_type(leaf);
        if typ >= AppmsgRow::type_first {
            return typ;
        }
        self.appmsg_local(typ)
            .map(|a| self.appmsgs[a].typ)
            .unwrap_or(0)
    }

    /// Returns the proc id the x2cli library's own request ids carry, which
    /// the request ids of the metric definitions carry too.
    pub fn proc_id(&self) -> ProcId {
        self.cfg.proc_id
    }

    /// MetricDef: defines the metric NAME, `<client>.<name>`, of TYPE in UNIT,
    /// which the app publishes through its session at the gateway, and returns
    /// its handle; a NAME already defined returns the metric it names.  The
    /// gateway keeps it as `client.<principal>.<client>.<name>`.  LABEL is the
    /// metric's label tuple, printed: its head is the Prometheus family and each
    /// attribute a label, and empty leaves the metric off the /metrics page.  The
    /// call records the metric and returns; the definition is owed to the session
    /// and goes out once the connection is logged in, and again on every login.
    /// A gateway that refuses it answers UAGwErrorMsg under
    /// [`MetricId::request_id`], which ends neither the client nor its
    /// checkpoint.
    pub fn metric_def(
        &mut self,
        name: &[u8],
        typ: MetricType,
        unit: Unit,
        label: &[u8],
    ) -> MetricId {
        let at = self.metrics.iter().position(|m| m.name == name);
        let index = match at {
            Some(i) => self.metrics[i].index,
            None => {
                let index = self.metric_top;
                self.metric_top += 1;
                self.metrics.push(MetricReg {
                    index,
                    name: name.to_vec(),
                    typ,
                    unit,
                    label: label.to_vec(),
                    value: 0,
                    n: 0,
                    def_sent: false,
                    queued: false,
                });
                self.metric_queue(index);
                index
            }
        };
        MetricId(index)
    }

    /// MetricSetN: sets M to VALUE with N updates in all, and owes the new value
    /// to the session, when either differs from what M holds.  A value set again
    /// before the loop takes the output replaces the one owed.
    pub fn metric_set_n(&mut self, m: MetricId, value: u64, n: u64) {
        let Some(at) = self.metrics.iter().position(|r| r.index == m.0) else {
            return;
        };
        if value != self.metrics[at].value || n != self.metrics[at].n {
            self.metrics[at].value = value;
            self.metrics[at].n = n;
            self.metric_queue(m.0);
        }
    }

    /// MetricSet: sets M to VALUE, counting one update, when VALUE differs from
    /// the value M holds, since a reader learns only from a change.
    pub fn metric_set(&mut self, m: MetricId, value: u64) {
        if let Some(r) = self.metrics.iter().find(|r| r.index == m.0)
            && value != r.value
        {
            let n = r.n + 1;
            self.metric_set_n(m, value, n);
        }
    }

    /// MetricUndef: retires M and forgets it.  When the session holds its
    /// definition, the retirement goes out now; otherwise no session holds the
    /// metric, and the row alone goes.  A refusal of the definition still in
    /// flight comes back under the definition's id, which [`metric_id_q`] still
    /// tells from an error of the app's own.
    pub fn metric_undef(&mut self, m: MetricId) {
        if let Some(at) = self.metrics.iter().position(|r| r.index == m.0) {
            let sent = self.metrics[at].def_sent;
            if self.metric_up && self.phase == Phase::Up && sent {
                send(&mut self.out, &UGUndefMetricMsg { metric_index: m.0 });
            }
            self.metrics.remove(at);
            self.metric_send.retain(|&i| i != m.0);
        }
    }

    /// MetricSettleAsk: asks to hear that the gateway has handled every
    /// definition, value and retirement the app sent so far.  The request goes
    /// out behind them once the session holds the table, and
    /// [`X2cli::metric_settled`] turns true when the gateway answers it; the app
    /// also hears the answer as UAGwMsg.  A refusal of a definition comes back
    /// before the answer, since the gateway handles a connection's messages in
    /// order.  An app that ends right after its last set waits for this.  Each
    /// ask covers what the app sent before it: an ask after an answer starts a
    /// new settle, and an ask while the request is in flight has another request
    /// follow its answer.
    pub fn metric_settle_ask(&mut self) {
        let inflight = self.metric_settle_out && !self.metric_settle_done;
        self.metric_settle_owed = true;
        self.metric_settle_out = inflight;
        self.metric_settle_done = false;
        self.metric_settle_again = inflight;
    }

    /// Says whether the app asked to settle, nothing is owed to the session, and
    /// the gateway answered the request.
    pub fn metric_settled(&self) -> bool {
        self.metric_settle_owed && self.metric_settle_done && self.metric_send.is_empty()
    }

    /// Puts metric INDEX on the send list, at the end, once.
    fn metric_queue(&mut self, index: u32) {
        if let Some(r) = self.metrics.iter_mut().find(|r| r.index == index)
            && !r.queued
        {
            r.queued = true;
            self.metric_send.push(index);
        }
    }

    /// MetricRestate: owes the whole table to the session that just logged in and
    /// holds none of it: every definition and value goes out again, in the order
    /// the app defined them, so the gateway's metrics resume where the last
    /// session left them, and a gateway that refuses the metrics past its bound
    /// refuses the same ones on each login.  A settle answer that came on the
    /// session that is gone is forgotten, and the request goes out again.
    fn metric_restate(&mut self) {
        self.metric_send.clear();
        for r in &mut self.metrics {
            r.def_sent = false;
            r.queued = true;
            self.metric_send.push(r.index);
        }
        self.metric_up = true;
        self.metric_settle_out = false;
        self.metric_settle_done = false;
        self.metric_settle_again = false;
    }

    /// Sends the session what the app owes it: each metric's definition, when its
    /// session does not hold it yet, then the metric's value when it has one,
    /// then the settle request the app asked for.  The loop takes the output after
    /// each call, so the values set in one call go out once.
    fn metric_flush(&mut self) {
        if self.metric_up && self.phase == Phase::Up {
            for index in std::mem::take(&mut self.metric_send) {
                let Some(r) = self.metrics.iter_mut().find(|r| r.index == index) else {
                    continue;
                };
                r.queued = false;
                if !r.def_sent {
                    send(
                        &mut self.out,
                        &UGDefMetricMsg {
                            request_id: RequestId {
                                proc_id: self.cfg.proc_id,
                                value: METRIC_ID_BASE + u64::from(index),
                            },
                            metric_index: index,
                            metric_type: r.typ,
                            metric_unit: r.unit,
                            metric_name: &r.name,
                            label: &r.label,
                        },
                    );
                    r.def_sent = true;
                }
                if r.n > 0 {
                    send(
                        &mut self.out,
                        &UGPubMetricMsg {
                            metric_index: index,
                            vlast: r.value,
                            n: r.n,
                        },
                    );
                }
            }
            if self.metric_settle_owed && !self.metric_settle_out {
                send(
                    &mut self.out,
                    &UGEndRequestMsg {
                        request_id: RequestId {
                            proc_id: self.cfg.proc_id,
                            value: METRIC_SETTLE_ID,
                        },
                        text: b"",
                    },
                );
                self.metric_settle_out = true;
            }
        }
    }

    /// Takes the end MSG of a request: the answer to the settle request completes
    /// the settle, unless the app asked again while it was in flight: then
    /// another request goes out on the next flush, behind what the app sent
    /// since.  Returns whether MSG answers the settle request.
    fn metric_end(&mut self, msg: &GUEndRequestMsg) -> bool {
        let ret = msg.request_id.proc_id == self.cfg.proc_id
            && msg.request_id.value == METRIC_SETTLE_ID
            && self.metric_settle_out;
        if ret {
            let again = self.metric_settle_again;
            self.metric_settle_done = !again;
            self.metric_settle_out = !again;
            self.metric_settle_again = false;
        }
        ret
    }

    /// Sync: asks where held writer SID's stream ends once every publish sent
    /// before is sequenced.  One UASyncEndMsg ends it.
    pub fn sync(&mut self, sid: StreamId) -> Result<(), Refusal> {
        self.running()?;
        self.with_out(|x, out| x.app_sync(sid, out))
    }

    /// CloseStream: closes held stream SID for every open that holds it.
    pub fn close_stream(&mut self, sid: StreamId) -> Result<(), Refusal> {
        self.running()?;
        self.with_out(|x, out| x.app_close_stream(sid, out))
    }

    /// Send (lib_x2cli's out_WriteReserve of a raw message): sends MSG, one
    /// whole x2 frame, to the gateway as it is.
    pub fn send(&mut self, msg: &[u8]) -> Result<(), Refusal> {
        self.running()?;
        self.with_out(|x, out| x.app_send(msg, out))
    }

    /// ReadPause: holds the gateway's input while PAUSED, and releases it
    /// after.  The loop stops reading the connection meanwhile, and the x2cli
    /// library stops counting silence.  Refused only after the end.
    pub fn read_pause(&mut self, paused: bool) -> Result<(), Refusal> {
        if self.phase == Phase::Ended {
            return Err(refuse(Refusal::why_not_running));
        }
        self.paused = paused;
        Ok(())
    }

    /// Returns true while the app holds the gateway's input (ReadPause).
    pub fn read_paused(&self) -> bool {
        self.paused
    }

    /// Leave: ends the x2cli library for good.  The connection or the dial is
    /// hung up, and UAEndedMsg reason Success follows.
    pub fn leave(&mut self) -> Result<(), Refusal> {
        self.running()?;
        self.with_out(|x, out| x.end(Reason::Success, out));
        Ok(())
    }

    // ------------------------------------------------------------------------
    // The loop's reports.

    /// Dialed (lib_x2cli's Connect): the dial the x2cli library ordered
    /// connected when OK is set, and failed otherwise.
    pub fn dialed(&mut self, ok: bool) {
        if self.phase == Phase::Dialing {
            self.with_out(|x, out| {
                if ok {
                    x.connect(out);
                } else {
                    x.conn_failed(UAUnreachableMsg::why_dial, out);
                }
            });
        }
    }

    /// Lost: the connection reached its end of file, or failed.
    pub fn lost(&mut self) {
        if self.connected() {
            self.with_out(|x, out| x.drop_conn(false, out));
        }
    }

    /// BadFrame: the loop could not frame the connection's bytes, and hung the
    /// connection up.  The x2cli library takes it as a lost connection, as
    /// lib_x2cli takes a length its framing refuses.
    pub fn bad_frame(&mut self) {
        self.lost();
    }

    /// Tick: the time is NOW, in ns.  A tick dials a gateway whose backoff ran
    /// out, hangs up a dial past its timeout, counts the connection's silence
    /// and sends the heartbeat.
    pub fn tick(&mut self, now: u64) {
        if self.phase != Phase::Ended {
            self.with_out(|x, out| x.tick_at(now, out));
        }
    }

    /// Takes one FRAME the gateway sent (cd_conn_read_Step).  A frame the
    /// x2cli library does not consume reaches the app as UAGwMsg.  A consumed
    /// frame that does not decode, or that names nothing outstanding, ends the
    /// x2cli library with a protocol error.  A frame shorter than its header,
    /// or one that arrives with no connection, is dropped.  A frame whose type
    /// is a UA one is no gateway frame, and the loop reports it as a bad frame
    /// instead.
    pub fn gateway(&mut self, frame: &[u8]) {
        if frame.len() < 8 || !self.connected() {
            return;
        }
        self.silent = 0;
        let typ = frame_type(frame);
        self.with_out(|x, out| {
            if x.gw_input(typ, frame, out).is_err() {
                x.end(Reason::Protocol_error, out);
            }
        });
    }

    // ------------------------------------------------------------------------
    // Requests and reports, inside.

    /// Refuses the app's request id ID when it is reserved (proc 0, or at or
    /// above 2^40), or when the x2cli library holds an open or a fetch under
    /// it, a fetch it ended whose ends from the gateway are still to come
    /// included: a new fetch under that id would take the old one's answer.
    fn check_id(&self, id: RequestId) -> Result<(), Refusal> {
        if reserved_id(id) {
            return Err(refuse(Refusal::why_reserved));
        }
        let held = self.open_at.contains_key(&id_key(id))
            || self.fetches.iter().any(|f| f.id == id)
            || self.dead.iter().any(|d| d.id == id);
        if held {
            return Err(refuse(Refusal::why_in_use));
        }
        Ok(())
    }

    /// Returns the index of the held stream the app names SID.  A stream the
    /// x2cli library keeps only because something out could answer it again,
    /// with no hold, no role and no owed close, is no stream of the app's: to
    /// the app it closed, so a request on it is unknown.
    fn held(&self, sid: StreamId) -> Result<usize, Refusal> {
        self.stream_of(sid)
            .filter(|&s| {
                let s = &self.streams[s];
                !s.holders.is_empty() || s.write || s.read || s.close_owed
            })
            .ok_or(refuse(Refusal::why_unknown))
    }

    /// Returns the index of the held stream KEY.
    fn stream_of(&self, key: StreamId) -> Option<usize> {
        self.stream_at.get(&key.value).copied()
    }

    /// Returns the index of the held stream reopen R was sent for, or None once
    /// the x2cli library forgot it, whether or not a stream was held again
    /// under its key since.
    fn reopen_stream(&self, r: &Reopen) -> Option<usize> {
        self.stream_of(r.key)
            .filter(|&s| self.streams[s].serial == r.serial)
    }

    /// Returns the index of the app's open ID.
    fn open_of(&self, id: RequestId) -> Option<usize> {
        self.open_at.get(&id_key(id)).copied()
    }

    /// Returns the reopen out under ID.
    fn reopen_key(&self, id: RequestId) -> Option<u64> {
        let ours = id.proc_id == self.cfg.proc_id && self.reopens.contains_key(&id.value);
        ours.then_some(id.value)
    }

    /// Rebuilds the indexes of the opens, the held streams and the fetches,
    /// after one left its vector, and the count of the opens not ended.
    fn reindex(&mut self) {
        self.open_at.clear();
        self.nanswer = [0; 2];
        for (o, open) in self.opens.iter().enumerate() {
            self.open_at.entry(id_key(open.id)).or_insert(o);
            if !open.ended {
                self.nanswer[usize::from(open.mode != Openmode::read)] += 1;
            }
        }
        self.stream_at.clear();
        for (s, stream) in self.streams.iter().enumerate() {
            self.stream_at.insert(stream.key.value, s);
        }
        self.fetch_at.clear();
        for (f, fetch) in self.fetches.iter().enumerate() {
            self.fetch_at.entry(fetch.sid.value).or_insert(f);
        }
        // an open removed before its end may have been the last of its role
        if self.nanswer[0] == 0 || self.nanswer[1] == 0 {
            self.wake_waiting();
        }
    }

    /// Returns the mode of the app's open ID; read for an open the x2cli
    /// library forgot.
    fn mode_of(&self, id: RequestId) -> Openmode {
        self.open_of(id)
            .map_or(Openmode::read, |o| self.opens[o].mode)
    }

    /// Returns true when the app's open ID asks for the write role.
    fn writes(&self, id: RequestId) -> bool {
        self.mode_of(id) != Openmode::read
    }

    /// Returns true when held stream S may carry its owed sync on the
    /// connection: its write role is open there.
    fn ready(&self, s: usize) -> bool {
        self.phase == Phase::Up && self.streams[s].wlive
    }

    /// Returns true when held stream S may carry its owed close on the
    /// connection: the gateway holds it open there.
    fn close_ready(&self, s: usize) -> bool {
        self.phase == Phase::Up && self.streams[s].gk
    }

    /// SyncWaitQ: returns true while held stream S's owed sync waits to go out:
    /// the app owes it, it is out on no connection, and the x2cli library still
    /// holds the write role that it waits for.  The app made the sync before
    /// any close it owes on S, since app_sync refuses a sync while a close is
    /// owed, so that close goes out behind the sync (follow, app_close_stream).
    /// The wait ends at the write role's answer, which sends the sync, or at
    /// the end of a refused write reopen, which drops the sync (end_request).
    /// A write open is out by then, or settle_role sends its reopen next, since
    /// the owed close holds the role.
    fn sync_waits(&self, s: usize) -> bool {
        let stream = &self.streams[s];
        stream.sync_owed && !stream.sync_out && stream.write
    }

    /// Returns true when something holds stream S through the write role
    /// (WRITE set) or the read role: an open of that role, or the owed close
    /// when it holds the role.
    fn needed(&self, s: usize, write: bool) -> bool {
        let stream = &self.streams[s];
        stream.holders.iter().any(|&h| self.writes(h) == write)
            || (stream.close_owed && if write { stream.cwrite } else { stream.cread })
    }

    /// Returns true when something out on the connection could answer stream S
    /// in the write role (WRITE set) or the read role: an app open of that
    /// role's mode the gateway has not ended, released ones still out and ones
    /// waiting for the next login included, since the x2cli library cannot tell
    /// which streams its name selects; or a reopen of the role that the gateway
    /// has not refused.
    fn could_answer(&self, s: usize, write: bool) -> bool {
        let role = usize::from(write);
        self.nanswer[role] > 0 || self.streams[s].reopen_live[role] > 0
    }

    /// CloseDone: a gateway close or a refusal that ended the last hold on
    /// stream S completes the app's owed close.  A close out on the
    /// connection still gets its userreq answer, which the app hears too.
    fn close_done(&mut self, s: usize) {
        let stream = &mut self.streams[s];
        if stream.holders.is_empty() && stream.close_owed && !stream.cread && !stream.cwrite {
            stream.close_owed = false;
            self.touch(s);
            let stream = &mut self.streams[s];
            if std::mem::take(&mut stream.close_out) {
                let key = stream.key;
                self.stray_closes.push((key, true));
            }
        }
    }

    /// Returns the index of the held stream SID when a publish can go out on
    /// it now: the x2cli library holds its write role, open on a logged-in
    /// connection, and no close is owed.
    fn writer(&self, sid: StreamId) -> Result<usize, Refusal> {
        let s = self.held(sid)?;
        if !self.streams[s].write {
            return Err(refuse(Refusal::why_read_only));
        }
        if !self.streams[s].wlive || self.phase != Phase::Up || self.closing(s) {
            return Err(refuse(Refusal::why_not_open));
        }
        Ok(s)
    }

    /// Returns true when a close of held stream S is owed or out on the
    /// connection: the app's, or the x2cli library's own.  The gateway takes
    /// every role when it handles the close, so a publish or a sync sent behind
    /// it would find no role.
    fn closing(&self, s: usize) -> bool {
        let key = self.streams[s].key;
        self.streams[s].close_owed || self.stray_closes.iter().any(|&(k, _)| k == key)
    }

    /// OpenStream: opens every stream NAME selects, under the app's request id
    /// ID, in MODE and REPLICA.  The open goes out now when the connection is
    /// logged in, and at the next login otherwise.  Its answers reach the app
    /// as UAOpenedMsg and UAGwErrorMsg, and UAOpenEndMsg ends it.
    fn app_open(
        &mut self,
        id: RequestId,
        name: &[u8],
        mode: Openmode,
        replica: u8,
        out: &mut Output,
    ) -> Result<(), Refusal> {
        self.check_id(id)?;
        let replica = if replica == 0 {
            REPLICA_DEFAULT
        } else {
            replica
        };
        self.opens.push(Open {
            id,
            name: name.to_vec(),
            mode,
            replica,
            out: false,
            ended: false,
            closing: false,
            answered: Vec::new(),
        });
        self.open_at.insert(id_key(id), self.opens.len() - 1);
        self.nanswer[usize::from(mode != Openmode::read)] += 1;
        if self.phase == Phase::Up {
            self.send_open(self.opens.len() - 1, out);
        }
        Ok(())
    }

    /// Sends open O as the app made it, under the app's request id.
    fn send_open(&mut self, o: usize, out: &mut Output) {
        let open = &mut self.opens[o];
        open.out = true;
        send(
            out,
            &UGOpenStreamMsg {
                request_id: open.id,
                mode: open.mode,
                replica: open.replica,
                name: &open.name,
            },
        );
    }

    /// PublishSeqmsg, once per record: sends the records of PAYLOAD on held
    /// writer SID, record k at seqno FIRST + k, each a Seqmsg under the
    /// stream's current write handle.  Pubcredit can stop the publish at a
    /// record, which the refusal names; the records ahead of it went out.
    fn app_publish(
        &mut self,
        sid: StreamId,
        first: u64,
        payload: &[u8],
        out: &mut Output,
    ) -> Result<(), Refusal> {
        // a publish refused whole names its first record, which did not go out
        let whole = |r: Refusal| Refusal { seq: first, ..r };
        // unknown (3) comes ahead of read only (7) in the refusal order, and a
        // payload that does not split, or whose last record's seqno does not
        // fit, is unknown
        self.held(sid).map_err(whole)?;
        let recs = split_frames(payload).ok_or(whole(refuse(Refusal::why_unknown)))?;
        first
            .checked_add(recs.len().saturating_sub(1) as u64)
            .ok_or(whole(refuse(Refusal::why_unknown)))?;
        let s = self.writer(sid).map_err(whole)?;
        // a record past the next position would reach the gateway past its
        // eof, after a reopen the producer has not replayed from
        if first > self.streams[s].next {
            return Err(whole(refuse(Refusal::why_past_next)));
        }
        if !self.appmsg_out_ok(&recs) {
            return Err(whole(refuse(Refusal::why_unsettled)));
        }
        // the app's messages leave with the cluster's type numbers, and an app
        // that registered nothing sends its frames as written
        let recs: Vec<Cow<[u8]>> = recs
            .into_iter()
            .map(|r| {
                if self.appmsgs.is_empty() {
                    Cow::Borrowed(r)
                } else {
                    Cow::Owned(self.appmsg_out(r))
                }
            })
            .collect();
        let handle = self.streams[s].handle;
        for (k, rec) in recs.iter().enumerate() {
            let seq = first + k as u64;
            let msg = Seqmsg {
                stream_id: handle,
                seq: SeqType { value: seq },
                src: self.cfg.proc_id,
                timestamp: UnTime {
                    value: self.now as i64,
                },
                payload: rec,
            };
            if !self.credit(s, msg.size() as u64, out) {
                return Err(Refusal {
                    why: Refusal::why_no_room,
                    seq,
                });
            }
            send(out, &msg);
            let stream = &mut self.streams[s];
            stream.next = stream.next.max(seq.saturating_add(1));
        }
        Ok(())
    }

    /// PubWrite of a UGPubMsg: publishes the messages of PAYLOAD on held
    /// writer SID with an ack, under the app's request id ID and the stream's
    /// current write handle.  The gateway numbers them, and its GUAckMsg
    /// reaches the app as UAAckedMsg or UARejectedMsg.  Pubcredit admits the
    /// publish whole or not at all.
    fn app_publish_ack(
        &mut self,
        id: RequestId,
        sid: StreamId,
        payload: &[u8],
        out: &mut Output,
    ) -> Result<(), Refusal> {
        self.check_id(id)?;
        let s = self.writer(sid)?;
        let recs = split_frames(payload).unwrap_or_default();
        if !self.appmsg_out_ok(&recs) {
            return Err(refuse(Refusal::why_unsettled));
        }
        // the app's messages leave with the cluster's type numbers
        let sent: Cow<[u8]> = if recs.is_empty() || self.appmsgs.is_empty() {
            Cow::Borrowed(payload)
        } else {
            Cow::Owned(recs.into_iter().flat_map(|r| self.appmsg_out(r)).collect())
        };
        let payload = &sent[..];
        let msg = UGPubMsg {
            from: self.cfg.proc_id,
            request_id: id,
            stream_id: self.streams[s].handle,
            timestamp: UnTime {
                value: self.now as i64,
            },
            record: payload,
        };
        if !self.credit(s, msg.size() as u64, out) {
            return Err(refuse(Refusal::why_no_room));
        }
        send(out, &msg);
        Ok(())
    }

    /// PubRoomQ, then PubWrite or PubStall: decides whether a publish of N
    /// wire bytes on held stream S fits the connection's grant on its
    /// partition, and returns true when it does.  A publish fits with no grant,
    /// within the limit, or when it is larger than the window.  One that fits
    /// is counted, and when the next one of its size would pass the limit the
    /// count is reported ahead of it.  One that does not fit reports the count
    /// and marks the stream for UAPubRoomMsg.  Each limit is reported once.
    fn credit(&mut self, s: usize, n: u64, out: &mut Output) -> bool {
        if !self.cfg.pubcredit {
            return true;
        }
        let key = self.streams[s].key;
        let part = part_of(key).value;
        let Some(g) = self.grants.iter_mut().find(|g| g.part == part) else {
            return true;
        };
        let fits = g.count + n <= g.limit || n > g.window;
        if fits {
            g.count += n;
        }
        if (!fits || g.count + n > g.limit) && g.asked != Some(g.limit) {
            g.asked = Some(g.limit);
            send(
                out,
                &UGPubcreditMsg {
                    stream_id: StreamId { value: part },
                    nbyte: g.count,
                },
            );
        }
        if !fits && !self.room.contains(&key) {
            self.room.push(key);
        }
        fits
    }

    /// Sync: asks where held writer SID's stream ends once every publish sent
    /// before is sequenced.  The sync goes out now when the stream is open on
    /// the connection, and when it opens again otherwise.  One UASyncEndMsg
    /// ends it.  One sync per stream is owed at a time.
    fn app_sync(&mut self, sid: StreamId, out: &mut Output) -> Result<(), Refusal> {
        let s = self.held(sid)?;
        if !self.streams[s].write {
            return Err(refuse(Refusal::why_read_only));
        }
        if self.streams[s].sync_owed {
            return Err(refuse(Refusal::why_in_use));
        }
        if self.closing(s) {
            return Err(refuse(Refusal::why_not_open));
        }
        self.streams[s].sync_owed = true;
        if self.ready(s) {
            self.send_sync(s, out);
        }
        Ok(())
    }

    /// Sends held stream S's owed sync under its write handle.
    fn send_sync(&mut self, s: usize, out: &mut Output) {
        self.nsync += 1;
        let stream = &mut self.streams[s];
        stream.sync_out = true;
        stream.sync_at = self.nsync;
        send(
            out,
            &UGSyncMsg {
                stream_id: stream.handle,
            },
        );
    }

    /// CloseStream: closes held stream SID for every open that holds it.  The
    /// close goes out now when the gateway holds the stream open on the
    /// connection, and with its first answer otherwise.  It goes out behind
    /// the app's sync of the stream while that sync waits to go out
    /// (sync_waits), so the gateway reads the two in the order the app made
    /// them.  It is owed until the gateway answers userreq, which reaches the
    /// app as one UAClosedMsg and ends every hold.  Until then the close holds
    /// the stream through every role the x2cli library holds, so a lost
    /// connection reopens the stream and the close goes out again.
    fn app_close_stream(&mut self, sid: StreamId, out: &mut Output) -> Result<(), Refusal> {
        let s = self.held(sid)?;
        if self.streams[s].close_owed {
            return Err(refuse(Refusal::why_in_use));
        }
        self.touch(s);
        let stream = &mut self.streams[s];
        stream.close_owed = true;
        stream.cread = stream.read;
        stream.cwrite = stream.write;
        stream.quiet = false;
        // the app's sync, made before this close, waits for the write role to
        // open, and the close goes out right behind it (follow)
        if self.close_ready(s) && !self.sync_waits(s) {
            self.send_close(s, out);
        }
        Ok(())
    }

    /// Sends a close of held stream S under its write handle and an id of the
    /// x2cli library's: its owed close, or the x2cli library's close of a
    /// stream nothing holds.  The app's close answers the app's acts on the
    /// stream so far, so a close the x2cli library sends after it, of the
    /// stream a late answer opened again, is quiet.
    fn send_close(&mut self, s: usize, out: &mut Output) {
        let id = self.cli_id();
        let stream = &mut self.streams[s];
        stream.close_out = true;
        stream.quiet |= stream.close_owed;
        send(
            out,
            &UGCloseStreamMsg {
                request_id: id,
                stream_id: stream.handle,
            },
        );
    }

    /// CloseOpen: ends the app's open ID, which releases its hold on each of
    /// its streams.  A stream another open holds stays held, with every role it
    /// had: the gateway still grants them, since no close went out, and a lost
    /// connection reopens only the roles the remaining holders ask for.  A
    /// stream no open holds is closed once no open is out on the connection
    /// that could select it again (release_idle); each close answers
    /// UAClosedMsg.  An open the gateway has not ended is kept until its end,
    /// which sends no UAOpenEndMsg, and a stream it answers meanwhile takes no
    /// hold from it.
    fn app_close_open(&mut self, id: RequestId, out: &mut Output) -> Result<(), Refusal> {
        if reserved_id(id) {
            return Err(refuse(Refusal::why_reserved));
        }
        if !self.open_of(id).is_some_and(|o| !self.opens[o].closing) {
            return Err(refuse(Refusal::why_unknown));
        }
        // the release is the app's latest word on each stream it held, and
        // on each stream nothing holds, which it may still be answering
        for s in 0..self.streams.len() {
            let held = self.streams[s].holders.contains(&id);
            if held {
                self.streams[s].holders.retain(|&h| h != id);
                self.touch(s);
            }
            if held || self.streams[s].holders.is_empty() {
                self.streams[s].quiet = false;
            }
        }
        if let Some(o) = self.open_of(id) {
            if self.opens[o].out {
                self.opens[o].closing = true;
            } else {
                self.opens.remove(o);
                self.reindex();
            }
        }
        self.release_idle(out);
        Ok(())
    }

    /// Takes the write role off held stream S, with what only the write role
    /// carries: its owed sync, which a stray keeps when it is out, and its room
    /// mark.  The owed sync ends, UASyncEndMsg why 2, with the REASON and TEXT
    /// of a refused reopen.
    fn drop_write(&mut self, s: usize, reason: Reason, text: &[u8], out: &mut Output) {
        self.touch(s);
        let stream = &mut self.streams[s];
        stream.write = false;
        stream.wlive = false;
        stream.cwrite = false;
        let key = stream.key;
        if std::mem::take(&mut stream.sync_out) {
            self.stray_syncs.push(key);
        }
        self.end_sync(s, UASyncEndMsg::why_role_ended, reason, text, out);
        self.room.retain(|&k| k != key);
    }

    /// Ends held stream S's owed sync, when it has one, with UASyncEndMsg for
    /// WHY, REASON and TEXT.  A sync out on the connection is kept as a stray
    /// by the caller.
    fn end_sync(&mut self, s: usize, why: u8, reason: Reason, text: &[u8], out: &mut Output) {
        let stream = &mut self.streams[s];
        if std::mem::take(&mut stream.sync_owed) {
            tell(
                out,
                &UASyncEndMsg {
                    stream_id: stream.key,
                    eof: 0,
                    why,
                    reason,
                    text,
                },
            );
        }
    }

    /// Tells each open that holds held stream S through the write role that
    /// the role ended, UAWriteEndMsg for WHY with the gateway's CLOSEREASON or
    /// REASON and TEXT, in the order the opens were answered.
    fn tell_write_end(
        &self,
        s: usize,
        why: u8,
        closereason: Closereason,
        reason: Reason,
        text: &[u8],
        out: &mut Output,
    ) {
        let stream = &self.streams[s];
        for &h in stream.holders.iter().filter(|&&h| self.writes(h)) {
            tell(
                out,
                &UAWriteEndMsg {
                    request_id: h,
                    stream_id: stream.key,
                    why,
                    closereason,
                    reason,
                    text,
                },
            );
        }
    }

    /// Takes the read role off held stream S.
    fn drop_read(&mut self, s: usize) {
        self.touch(s);
        let stream = &mut self.streams[s];
        stream.read = false;
        stream.live = false;
        stream.cread = false;
    }

    /// Unheld: forgets every stream that no open holds, no close is owed on,
    /// and nothing out could answer: any such open or reopen could select it
    /// again, and a close sent ahead of its answer would take the role the
    /// answer granted.  The x2cli library closes the stream when the gateway
    /// holds it open on the connection, whatever roles it holds, one close at a
    /// time, and the close's answer reaches the app as UAClosedMsg; it drops
    /// the stream without a close otherwise.
    fn release_idle(&mut self, out: &mut Output) {
        let mut s = 0;
        while s < self.streams.len() {
            let unheld = self.streams[s].holders.is_empty()
                && !self.streams[s].close_owed
                && !self.could_answer(s, true)
                && !self.could_answer(s, false);
            if !unheld {
                s += 1;
                continue;
            }
            self.release(s, out);
        }
    }

    /// Closes held stream S, which nothing holds, when the gateway holds it
    /// open and no close of it is out, and forgets it.
    fn release(&mut self, s: usize, out: &mut Output) {
        let key = self.streams[s].key;
        let closing = self.streams[s].close_out || self.stray_closes.iter().any(|&(k, _)| k == key);
        if self.close_ready(s) && !closing {
            self.send_close(s, out);
        }
        self.forget(s, out);
    }

    /// Fetch: reads the positions [BEG, END) of the held stream, partition or
    /// lane SID under the app's request id ID, with FLAGS.  The fetch goes out
    /// now when the stream is open on the connection, and when it opens again
    /// otherwise, from the position consumed.  One fetch per stream id.
    fn app_fetch(
        &mut self,
        id: RequestId,
        sid: StreamId,
        beg: u64,
        end: u64,
        flags: FetchFlags,
        out: &mut Output,
    ) -> Result<(), Refusal> {
        self.check_id(id)?;
        // in use (5) comes ahead of unknown (3) in the refusal order
        if self.fetch_at.contains_key(&sid.value) {
            return Err(refuse(Refusal::why_in_use));
        }
        let s = self.held(sid)?;
        self.fetches.push(Fetch {
            id,
            sid,
            pos: beg,
            end,
            flags,
            out: false,
            abort: None,
        });
        self.fetch_at
            .entry(sid.value)
            .or_insert(self.fetches.len() - 1);
        if self.close_ready(s) {
            self.send_fetch(self.fetches.len() - 1, out);
        }
        Ok(())
    }

    /// StreamReread: sends fetch F from its position consumed.
    fn send_fetch(&mut self, f: usize, out: &mut Output) {
        let fetch = &mut self.fetches[f];
        fetch.out = true;
        send(
            out,
            &UGFetchMsg {
                request_id: fetch.id,
                stream_id: fetch.sid,
                beg_seq: fetch.pos,
                end_seq: fetch.end,
                pref_proc_id: ProcId::default(),
                flags: fetch.flags,
            },
        );
    }

    /// FetchAbort: ends the app's fetch ID.  A fetch out on the connection
    /// gets UGEndRequestMsg, and the gateway's end then reaches the app as
    /// UAFetchEndMsg.  A fetch not out ends at once, UAFetchEndMsg retcode 1
    /// with TEXT.  An id that names no fetch sends UGEndRequestMsg as it is,
    /// which ends a watch or a subscription the app sent with Send.  The id of
    /// an open is refused, since the abort would end the open early.
    fn app_fetch_abort(
        &mut self,
        id: RequestId,
        text: &[u8],
        out: &mut Output,
    ) -> Result<(), Refusal> {
        if reserved_id(id) {
            return Err(refuse(Refusal::why_reserved));
        }
        if self.open_of(id).is_some() {
            return Err(refuse(Refusal::why_in_use));
        }
        let end = UGEndRequestMsg {
            request_id: id,
            text,
        };
        match self.fetches.iter().position(|f| f.id == id) {
            Some(f) if self.fetches[f].out => {
                if self.fetches[f].abort.is_some() {
                    return Err(refuse(Refusal::why_in_use));
                }
                self.fetches[f].abort = Some(text.to_vec());
                send(out, &end);
            }
            Some(f) => {
                self.fetches.remove(f);
                self.reindex();
                tell(
                    out,
                    &UAFetchEndMsg {
                        request_id: id,
                        retcode: 1,
                        text,
                    },
                );
            }
            None if self.phase == Phase::Up => send(out, &end),
            None => return Err(refuse(Refusal::why_not_open)),
        }
        Ok(())
    }

    /// Writes the app's x2 message MSG to the gateway as it is (lib_x2cli's
    /// out_WriteReserve of a raw message), while the connection is logged in. A
    /// message that is not one whole frame is refused as unknown, and one the
    /// x2cli library sends itself as reserved, before the connection's phase is
    /// looked at.
    fn app_send(&mut self, msg: &[u8], out: &mut Output) -> Result<(), Refusal> {
        // the refusal order: unknown (3) and reserved (6) are judged from the
        // message alone, ahead of not open (2)
        match split_frames(msg).as_deref() {
            Some([one]) if reserved_type(frame_type(one)) => Err(refuse(Refusal::why_reserved)),
            Some([_]) if self.phase != Phase::Up => Err(refuse(Refusal::why_not_open)),
            Some([one]) => {
                out.gw.extend_from_slice(one);
                Ok(())
            }
            _ => Err(refuse(Refusal::why_unknown)),
        }
    }

    /// Takes the time NOW.  A tick dials a gateway whose backoff ran out, hangs
    /// up a dial past its timeout, counts the connection's silence and sends
    /// the heartbeat.  A tick more than 2 s after the one before, or one while
    /// the app holds the input, restarts the silence count.  The first tick
    /// starts the clock, so a dial made before it counts from it.
    fn tick_at(&mut self, now: u64, out: &mut Output) {
        if !self.clock {
            // the first tick starts the clock: what was stamped before it,
            // a dial or a heartbeat, counts from now
            self.clock = true;
            self.now = now;
            self.last_hb = now;
            for d in self.dialed_at.iter_mut().flatten() {
                *d = now;
            }
        }
        let dt = now.saturating_sub(self.now);
        self.now = now;
        match self.phase {
            Phase::Waiting => self.try_dial(out),
            Phase::Dialing => {
                let timeout = self.cfg.conn_timeout;
                if timeout > 0
                    && now.saturating_sub(self.dialed_at[self.gw].unwrap_or(now)) >= timeout
                {
                    out.hangup = true;
                    self.conn_failed(UAUnreachableMsg::why_timeout, out);
                }
            }
            Phase::Connecting | Phase::Authing | Phase::Up if self.hb_on => {
                if dt > TICK_GAP || self.paused {
                    self.silent = 0;
                } else {
                    self.silent += dt;
                }
                if self.silent >= self.silence() {
                    self.drop_conn(true, out);
                    return;
                }
                if now.saturating_sub(self.last_hb) >= HB_EVERY {
                    self.last_hb = now;
                    send(out, &HbMsg {});
                }
            }
            _ => {}
        }
    }

    // ------------------------------------------------------------------------
    // The connection.

    /// BeginConnect: dials gateway 0 of the binding's rotation.
    fn begin(&mut self, out: &mut Output) {
        self.gw = 0;
        self.ntried = 0;
        self.nspent = 0;
        self.phase = Phase::Waiting;
        self.try_dial(out);
    }

    /// Returns the silence after which the x2cli library drops the current
    /// connection, in ns: the deadline the gateway granted at connect, or
    /// 10 s before the answer or when it granted 0.
    fn silence(&self) -> u64 {
        if self.hbtimeout != 0 {
            u64::from(self.hbtimeout) * 1_000_000_000
        } else {
            SILENCE
        }
    }

    /// Dials the next gateway when its backoff allows, and otherwise waits for
    /// a tick that does.
    fn try_dial(&mut self, out: &mut Output) {
        let backoff = self.cfg.conn_backoff;
        let ready = self.dialed_at[self.gw].is_none_or(|t| self.now >= t.saturating_add(backoff));
        if ready {
            self.dialed_at[self.gw] = Some(self.now);
            self.phase = Phase::Dialing;
            out.dial = true;
        } else {
            self.phase = Phase::Waiting;
        }
    }

    /// ReconnectOrExit: a dial failed or a connection ended, for the reason WHY,
    /// one of the UAUnreachableMsg why constants (dial, timeout, lost).  Before the
    /// first login, the failure that makes every gateway of the rotation fail
    /// once tells the app UAUnreachableMsg with WHY, once; the x2cli library
    /// dials on.  Each failure spends a gateway of the current pass, and a pass
    /// that ends spends a retry; with none left the x2cli library ends.
    /// Otherwise the next gateway is dialed.
    fn conn_failed(&mut self, why: u8, out: &mut Output) {
        self.phase = Phase::Waiting;
        if let Some(n) = &mut self.nfail {
            *n += 1;
            if *n == self.ngw {
                tell(out, &UAUnreachableMsg { why });
            }
        }
        self.ntried += 1;
        if self.ntried >= self.ngw {
            self.ntried = 0;
            if self.nspent >= self.cfg.conn_max_retry {
                self.end(Reason::Gateway_unreachable, out);
                return;
            }
            self.nspent += 1;
        }
        self.gw = (self.gw + 1) % self.ngw;
        self.try_dial(out);
    }

    /// The dial succeeded: sends UGConnectMsg with the heartbeat, the
    /// signature, the fsid and pubcredit the x2cli library asks for.
    fn connect(&mut self, out: &mut Output) {
        self.phase = Phase::Connecting;
        self.silent = 0;
        self.last_hb = self.now;
        self.hb_on = false;
        self.hbtimeout = 0;
        send(
            out,
            &UGConnectMsg {
                heartbeat: self.cfg.hb as u8,
                hbtimeout: self.cfg.hbtimeout,
                signature: x2gen::algo::Signature {
                    signature: x2gen::Client_Signature,
                },
                protover: x2gen::x2::Protover {
                    major: x2gen::x2::Nsversion_major,
                    minor: x2gen::x2::Nsversion_minor,
                },
                fsid: Uuid { value: self.fsid },
                pubcredit: self.cfg.pubcredit as u8,
            },
        );
    }

    /// The gateway answered the connect.  Another fsid than the one learned
    /// ends the x2cli library (LockFsid).  The gateway judged this client's
    /// protocol version before it answered, so the answer is the acceptance.
    /// An answer that names a cluster other than `cfg.env`, the cluster the
    /// operator meant, ends the x2cli library (Unauthorized) before any login
    /// goes out, so the token stays here (cluster_mismatch in lib_x2cli's
    /// In_GUConnectMsg), and `mismatch` returns the name it gave.  Otherwise
    /// the x2cli library learns the fsid and sends the login, with the bearer
    /// token as OAUTHBEARER, or empty with no token.
    fn connect_answer(&mut self, msg: &GUConnectMsg, out: &mut Output) {
        if self.fsid != [0u8; 16] && msg.fsid.value != self.fsid {
            self.end(Reason::Bad_filesystem, out);
            return;
        }
        if !self.cfg.env.is_empty() && msg.clustername != self.cfg.env.as_slice() {
            self.announced = Some(msg.clustername.to_vec());
            self.end(Reason::Unauthorized, out);
            return;
        }
        self.fsid = msg.fsid.value;
        self.granted = Granted {
            acklevel: msg.acklevel,
            hbtimeout: msg.hbtimeout,
            clustername: msg.clustername.to_vec(),
        };
        self.hb_on = self.cfg.hb && msg.heartbeat != 0;
        self.hbtimeout = msg.hbtimeout;
        self.phase = Phase::Authing;
        let mut data = Vec::new();
        let mechanism: &[u8] = if self.cfg.token.is_empty() {
            b""
        } else {
            data.extend_from_slice(b"n,,\x01auth=Bearer ");
            data.extend_from_slice(&self.cfg.token);
            data.extend_from_slice(b"\x01\x01");
            b"OAUTHBEARER"
        };
        send(
            out,
            &UGAuthMsg {
                status: AuthStatus::success,
                mechanism,
                data: &data,
            },
        );
    }

    /// The gateway answered the login.  Unavailable, a valid credential the
    /// cluster admits no login for now, is a lost connection: the x2cli library
    /// hangs up and dials again within its retry budget.  Any other refusal
    /// ends the x2cli library.  A success clears the retry counts, tells the app (h_auth_ok), and
    /// restates what the last connection took with it: every open the gateway
    /// had not ended, in the order the app made them (OpenSendDrain), then a
    /// reopen of each role of each held stream that none of them restores, in
    /// the order the streams were first answered (SendReopen).
    fn login(&mut self, msg: &GUAuthMsg, out: &mut Output) {
        if msg.status == AuthStatus::unavailable {
            self.drop_conn(true, out);
            return;
        }
        if msg.status != AuthStatus::success {
            self.end(Reason::Unauthorized, out);
            return;
        }
        self.phase = Phase::Up;
        self.ntried = 0;
        self.nspent = 0;
        self.nfail = None;
        let g = &self.granted;
        tell(
            out,
            &UAAuthOkMsg {
                acklevel: g.acklevel,
                hbtimeout: g.hbtimeout,
                user: msg.username,
                clustername: &g.clustername,
            },
        );
        for o in 0..self.opens.len() {
            if !self.opens[o].ended && !self.opens[o].closing {
                self.send_open(o, out);
            }
        }
        // the roles are recomputed from what holds each stream: a role nothing
        // holds lapses here, and each role something holds is opened again,
        // unless a resent open of that role's mode may answer it; the x2cli
        // library cannot tell which streams an open's name selects, so the end
        // of that open settles the role (settle_touched)
        let mut resent = [false; 2];
        for o in self.opens.iter().filter(|o| o.out) {
            resent[usize::from(o.mode != Openmode::read)] = true;
        }
        for s in 0..self.streams.len() {
            for write in [true, false] {
                let resent = resent[usize::from(write)];
                if resent && self.needed(s, write) {
                    // the resent open's end settles the role
                    self.wait(s);
                }
                if !self.needed(s, write) {
                    if write && self.streams[s].write {
                        self.drop_write(s, Reason::default(), b"", out);
                    } else if !write {
                        self.drop_read(s);
                    }
                } else if !resent {
                    self.send_reopen(s, write, out);
                }
            }
        }
        self.release_idle(out);
        // the layouts the app registered are asked for now, again when an ask
        // went with a lost connection
        self.appmsg_login(out);
        self.metric_restate();
    }

    /// Settle, the GwReconcile and ReopenHold of lib_x2cli, run at the end of
    /// every open and reopen, released or not.  Each role of a stream that is
    /// not open on the connection, and that nothing out could answer, is worked
    /// out from what holds the stream: a role nothing holds lapses, a write
    /// role with its owed sync and room mark, so a publish is refused as read
    /// only; a role something holds is opened again.  At a login the x2cli
    /// library sends no reopen for a role that a resent open may answer; when
    /// the open ends without doing so, the stream would otherwise stay held and
    /// closed for good.  Then a stream nothing holds is closed or dropped.
    /// Only the streams listed since the last settle are settled (touch), in
    /// the order they were first answered: no other stream's holds, roles or
    /// answerers changed, so a settle of it would do nothing, and opens ending
    /// one after another would otherwise cost the square of the streams held.
    fn settle_touched(&mut self, out: &mut Output) {
        let mut todo: Vec<(usize, StreamId)> = Vec::new();
        for key in std::mem::take(&mut self.unsettled) {
            if let Some(s) = self.stream_of(key) {
                self.streams[s].unsettled = false;
                todo.push((s, key));
            }
        }
        todo.sort_by_key(|&(s, _)| s);
        // a release removes a stream from the vector, which keeps the order of
        // the others, so each is found again by its key
        for (_, key) in todo {
            self.settle_stream(key, out);
        }
    }

    /// Lists held stream S for the next settle (settle_touched): its holds,
    /// its roles or what could answer it changed.
    fn touch(&mut self, s: usize) {
        if !self.streams[s].unsettled {
            self.streams[s].unsettled = true;
            let key = self.streams[s].key;
            self.unsettled.push(key);
        }
    }

    /// Lists held stream S as waiting for the end of the app's opens.
    fn wait(&mut self, s: usize) {
        if !self.streams[s].waiting {
            self.streams[s].waiting = true;
            let key = self.streams[s].key;
            self.waiting.push(key);
        }
    }

    /// The last app open of a role ended: every stream that waited for the
    /// opens is settled again at this end.
    fn wake_waiting(&mut self) {
        for key in std::mem::take(&mut self.waiting) {
            if let Some(s) = self.stream_of(key) {
                self.streams[s].waiting = false;
                self.touch(s);
            }
        }
    }

    /// Returns true when only an app open the gateway has not ended could
    /// answer held stream S in the role WRITE.
    fn waits_on_open(&self, s: usize, write: bool) -> bool {
        let role = usize::from(write);
        self.nanswer[role] > 0 && self.streams[s].reopen_live[role] == 0
    }

    /// Settles the role WRITE of held stream S, given whether something out
    /// could answer it (ANSWERABLE), a reopen of it is out (REOPENING), and
    /// something holds the stream through it (NEEDED): a role open on the
    /// connection or one something could answer waits; a role nothing holds
    /// lapses; a role something holds is opened again.
    fn settle_role(
        &mut self,
        s: usize,
        write: bool,
        answerable: bool,
        reopening: bool,
        needed: bool,
        out: &mut Output,
    ) {
        let stream = &self.streams[s];
        let open = if write { stream.wlive } else { stream.live };
        let held = if write { stream.write } else { stream.read };
        if !open && (needed || held) && self.waits_on_open(s, write) {
            // only an app open could answer the role: the end of the last
            // such open settles it
            self.wait(s);
        }
        if open || answerable {
        } else if !needed && held && write {
            self.drop_write(s, Reason::default(), b"", out);
        } else if !needed && held {
            self.drop_read(s);
        } else if needed && self.phase == Phase::Up && !reopening {
            self.send_reopen(s, write, out);
        }
    }

    /// Settles the one held stream KEY, the stream a reopen's end changed: a
    /// reopen's end removes that reopen and the role it refused, and touches
    /// no other stream's opens, reopens or holders, so the other streams are
    /// as the last settle left them, except a stream whose reopen the gateway
    /// refused since, which the caller settles too (unsettled).  After a
    /// reconnect every held stream has a reopen out, and settling them all at
    /// each end would cost the square of the streams held, of which these are
    /// the terms that changed.
    fn settle_stream(&mut self, key: StreamId, out: &mut Output) {
        if let Some(s) = self.stream_of(key) {
            for write in [true, false] {
                let answerable = self.could_answer(s, write);
                let reopening = self.streams[s].reopen_out[usize::from(write)] > 0;
                let needed = self.needed(s, write);
                self.settle_role(s, write, answerable, reopening, needed, out);
            }
            let free = self.streams[s].holders.is_empty() && !self.streams[s].close_owed;
            let unheld = free && !self.could_answer(s, true) && !self.could_answer(s, false);
            if free && !unheld && (self.waits_on_open(s, true) || self.waits_on_open(s, false)) {
                self.wait(s);
            }
            if unheld {
                self.release(s, out);
            }
        }
    }

    /// SendReopen: opens held stream S again by its resolved name, under an id
    /// of the x2cli library's, to restore the write role when WRITE is set and
    /// the read role otherwise.  A read reopen opens it read.  A write reopen
    /// takes the mode and replica of the first write open that holds the
    /// stream, and of the first write open that granted the role when only the
    /// owed close holds it.
    fn send_reopen(&mut self, s: usize, write: bool, out: &mut Output) {
        let id = self.cli_id();
        let stream = &self.streams[s];
        let first = stream
            .holders
            .iter()
            .find(|&&h| self.writes(h) == write)
            .and_then(|&h| self.open_of(h).map(|o| &self.opens[o]));
        let (mode, replica) = match first {
            _ if !write => (Openmode::read, REPLICA_DEFAULT),
            Some(o) => (o.mode, o.replica),
            None => (stream.wmode, stream.wreplica),
        };
        send(
            out,
            &UGOpenStreamMsg {
                request_id: id,
                mode,
                replica,
                name: &stream.name,
            },
        );
        let role = usize::from(write);
        self.streams[s].reopen_out[role] += 1;
        self.streams[s].reopen_live[role] += 1;
        let (key, serial) = (self.streams[s].key, self.streams[s].serial);
        self.reopens.insert(
            id.value,
            Reopen {
                key,
                serial,
                write,
                answered: false,
                heard: false,
                refused: false,
                reason: Reason::default(),
                text: Vec::new(),
            },
        );
    }

    /// The connection ended: with Lost or BadFrame, or, with HANGUP set, with
    /// the x2cli library's own hangup for silence or an unavailable login.  The app hears
    /// UADisconnectedMsg, and the next gateway is dialed when the budget
    /// allows.
    fn drop_conn(&mut self, hangup: bool, out: &mut Output) {
        if hangup {
            out.hangup = true;
        }
        self.lose(out);
        self.conn_failed(UAUnreachableMsg::why_lost, out);
    }

    /// The x2cli library ends: every owed sync ends, UASyncEndMsg why 3.
    fn end_syncs(&mut self, out: &mut Output) {
        for s in 0..self.streams.len() {
            self.end_sync(
                s,
                UASyncEndMsg::why_x2cli_ended,
                Reason::default(),
                b"",
                out,
            );
        }
    }

    /// Leave: ends the x2cli library for good, for REASON, an x2.Reason that is
    /// Success when the app left.  The connection or the dial is hung up, a
    /// connection that came up is reported lost, every owed sync ends, and the
    /// app is told UAEndedMsg with REASON.  The x2cli library dials no more.
    fn end(&mut self, reason: Reason, out: &mut Output) {
        let connected = self.connected();
        if connected || self.phase == Phase::Dialing {
            out.hangup = true;
        }
        if connected {
            tell(out, &UADisconnectedMsg {});
        }
        self.phase = Phase::Ended;
        self.end_syncs(out);
        tell(out, &UAEndedMsg { reason });
    }

    /// Returns true while the x2cli library holds a connection that dialed.
    fn connected(&self) -> bool {
        matches!(self.phase, Phase::Connecting | Phase::Authing | Phase::Up)
    }

    // ------------------------------------------------------------------------
    // App type numbers (lib_x2cli's appmsg.cpp).

    /// Returns the index of the layout that translates the app's number TYP.
    fn appmsg_local(&self, typ: u32) -> Option<usize> {
        // a second layout of a number comes after the first, which
        // translates, and a layout outside the app's numbers translates none
        self.appmsgs
            .iter()
            .position(|a| a.local_type == typ && typ != 0 && typ < AppmsgRow::type_first)
    }

    /// Tells the app that layout A settled (h_appmsg), once each.
    fn appmsg_tell(&self, a: usize, out: &mut Output) {
        let reg = &self.appmsgs[a];
        tell(
            out,
            &UAAppmsgMsg {
                schema_id: SchemaId {
                    value: Uuid { value: reg.id },
                },
                local_type: reg.local_type,
                cluster_type: reg.typ,
                error: reg.error.as_bytes(),
            },
        );
    }

    /// AppmsgRegister of TEXT, the bytes of a layout.
    fn app_appmsg_register(&mut self, text: &[u8], out: &mut Output) -> Result<(), Refusal> {
        let text_str = String::from_utf8_lossy(text);
        let Some(msg) = lib_x2prot::read_msg(lib_x2prot::get_openacr_first_row(&text_str)) else {
            return Err(refuse(Refusal::why_unknown));
        };
        let id = lib_x2prot::get_schema_id(3, msg.ctype.as_bytes(), text);
        let found = self.appmsgs.iter().position(|a| a.id == id);
        if let Some(a) = found {
            // a refusal of the office's is of a layout that translates its
            // number, which the x2cli library's own refusals never do
            let reg = &self.appmsgs[a];
            let office = reg.typ == 0 && !reg.error.is_empty();
            if office && self.appmsg_local(self.appmsgs[a].local_type) == Some(a) {
                let reg = &mut self.appmsgs[a];
                reg.error.clear();
                reg.refusal.clear();
            }
        } else {
            let local_type = msg.type_ as u32;
            let same = self.appmsg_local(local_type);
            let mut reg = AppmsgReg {
                id,
                local_type,
                ctype: msg.ctype.clone(),
                typ: 0,
                error: String::new(),
                refusal: String::new(),
                ask: None,
            };
            if local_type == 0 || local_type >= AppmsgRow::type_first {
                // a number of the cluster's range reads back as the
                // cluster's own, and 0 marks no type, so the app's numbers
                // lie below the range
                reg.error = format!(
                    "{} has type {}, outside the app's numbers 1 to {}",
                    reg.ctype,
                    local_type,
                    AppmsgRow::type_first - 1
                );
            } else if let Some(same) = same {
                // the x2cli library maps each of the app's numbers to one
                // cluster number, so a second layout of the number is refused,
                // and the first one keeps translating
                let first = &self.appmsgs[same];
                reg.error = format!(
                    "{} registered type {} already, under layout {}",
                    first.ctype,
                    local_type,
                    lib_x2prot::schema_id_text(&first.id)
                );
            }
            let refused = !reg.error.is_empty();
            self.appmsgs.push(reg);
            if refused {
                self.appmsg_tell(self.appmsgs.len() - 1, out);
            }
        }
        self.appmsg_ask_drain(out);
        Ok(())
    }

    /// AppmsgAskDrain: asks the office, on the connection once it has logged in,
    /// for the number of each registered layout that has neither a number nor a
    /// refusal and is not asked for yet, with the command appmsg <id> -create
    /// under a request id of the x2cli library's.
    fn appmsg_ask_drain(&mut self, out: &mut Output) {
        if self.phase != Phase::Up {
            return;
        }
        for a in 0..self.appmsgs.len() {
            if self.appmsgs[a].settled() || self.appmsgs[a].ask.is_some() {
                continue;
            }
            let id = self.cli_id();
            self.appmsgs[a].ask = Some(id);
            let line = format!(
                "appmsg {} -create",
                lib_x2prot::schema_id_text(&self.appmsgs[a].id)
            );
            send(
                out,
                &UGCmdMsg {
                    request_id: id,
                    target_proc: Default::default(),
                    payload: line.as_bytes(),
                },
            );
        }
    }

    /// AppmsgLogin: asks again, on the connection that just logged in, for
    /// every layout with neither a number nor a refusal.  An answer to an ask
    /// out on the lost connection names a request id the x2cli library no
    /// longer holds, and reaches the app as UAGwMsg.
    fn appmsg_login(&mut self, out: &mut Output) {
        for a in &mut self.appmsgs {
            a.ask = None;
            a.refusal.clear();
        }
        self.appmsg_ask_drain(out);
    }

    /// In_GUCmdOutputMsg: takes MSG, one output message of a command, and
    /// returns whether it answers an appmsg ask of the x2cli library's.  The
    /// command runs on the office of every node, and only the writer's office
    /// answers with the x2db.appmsg row of the layout's id, so the row gives
    /// the layout its number as it arrives, and the app hears UAAppmsgMsg.  A
    /// stderr line may come from any office, or from the gateway, ahead of the
    /// writer's row, so it settles nothing: the first one is kept, and the end
    /// of the command makes it the refusal when no row came (appmsg_end).
    fn appmsg_output(&mut self, msg: &GUCmdOutputMsg, out: &mut Output) -> bool {
        let Some(a) = self
            .appmsgs
            .iter()
            .position(|a| a.ask == Some(msg.request_id))
        else {
            return false;
        };
        let stderr = msg.logcat == b"stderr";
        let text = String::from_utf8_lossy(msg.text);
        for line in text.split('\n') {
            let line = line.strip_suffix('\r').unwrap_or(line);
            let tup = algo_lib::Tuple::read(line);
            let reg = &mut self.appmsgs[a];
            if stderr && !line.is_empty() && reg.refusal.is_empty() {
                reg.refusal = line.to_string();
            } else if !stderr
                && tup.head == "x2db.appmsg"
                && reg.typ == 0
                && tup.get("appmsg") == lib_x2prot::schema_id_text(&reg.id)
            {
                reg.typ = lib_x2prot::read_appmsg_type(tup.get("type"));
                if reg.typ != 0 {
                    self.appmsg_tell(a, out);
                }
            }
        }
        true
    }

    /// AppmsgEnd: takes MSG, the end of a request, and returns whether it ends
    /// an appmsg ask; a layout that got no number by then is refused, with the
    /// first stderr line of the command.
    fn appmsg_end(&mut self, msg: &GUEndRequestMsg, out: &mut Output) -> bool {
        let Some(a) = self
            .appmsgs
            .iter()
            .position(|a| a.ask == Some(msg.request_id))
        else {
            return false;
        };
        self.appmsgs[a].ask = None;
        if !self.appmsgs[a].settled() {
            let reg = &mut self.appmsgs[a];
            reg.error = if reg.refusal.is_empty() {
                "the office gave the layout no type number".to_string()
            } else {
                reg.refusal.clone()
            };
            self.appmsg_tell(a, out);
        }
        true
    }

    /// AppmsgOut with apply false: says whether every app message among the
    /// frames RECS has its number.  A message sent under the app's own number
    /// would stay on the stream under a number another app may use.
    fn appmsg_out_ok(&self, recs: &[&[u8]]) -> bool {
        recs.iter().all(|rec| {
            let at = outermost_at(rec);
            head_frame(&rec[at..])
                .and_then(|leaf| self.appmsg_local(frame_type(leaf)))
                .is_none_or(|a| self.appmsgs[a].typ != 0)
        })
    }

    /// AppmsgOut with apply true: returns REC, one frame of a publish, with the
    /// cluster's number: its outermost app message takes the number the office
    /// gave its layout.  The app's bytes keep its own numbers.
    fn appmsg_out(&self, rec: &[u8]) -> Vec<u8> {
        let mut ret = rec.to_vec();
        let at = outermost_at(rec);
        if let Some(a) = head_frame(&rec[at..]).and_then(|leaf| self.appmsg_local(frame_type(leaf)))
        {
            ret[at..at + 4].copy_from_slice(&self.appmsgs[a].typ.to_le_bytes());
        }
        ret
    }

    /// AppmsgInOne over each message of BUF from AT to END, the messages of a
    /// record back to back: each outermost app message whose type is the
    /// number the office gave a registered layout takes the app's number back,
    /// in place.
    fn appmsg_in_payload(&self, buf: &mut [u8], mut at: usize, end: usize) {
        while let Some(frame) = head_frame(&buf[at..end]) {
            let n = frame.len();
            let leaf = at + outermost_at(frame);
            let typ = frame_type(&buf[leaf..]);
            if typ >= AppmsgRow::type_first
                && let Some(a) = self.appmsgs.iter().find(|a| a.typ == typ)
            {
                buf[leaf..leaf + 4].copy_from_slice(&a.local_type.to_le_bytes());
            }
            at += n;
        }
    }

    /// AppmsgIn: returns FRAME, a Txnmsg, with the app's own numbers.  An app
    /// that registered nothing reads FRAME as it came, with no copy.
    fn appmsg_in<'f>(&self, frame: &'f [u8]) -> Cow<'f, [u8]> {
        if self.appmsgs.is_empty() || frame.len() < Txnmsg::SIZE {
            return Cow::Borrowed(frame);
        }
        let mut buf = frame.to_vec();
        let end = head_frame(&buf).map(|f| f.len()).unwrap_or(0);
        self.appmsg_in_payload(&mut buf, Txnmsg::SIZE, end);
        Cow::Owned(buf)
    }

    /// AppmsgIn: returns FRAME, a GUQueryRecMsg, with the app's own numbers in
    /// each Txnmsg among its records.  An app that registered nothing reads
    /// FRAME as it came, with no copy.
    fn appmsg_in_query<'f>(&self, frame: &'f [u8]) -> Cow<'f, [u8]> {
        let rec_len = match GUQueryRecMsg::decode(frame) {
            Ok(m) if !self.appmsgs.is_empty() => m.rec.len(),
            _ => return Cow::Borrowed(frame),
        };
        let mut buf = frame.to_vec();
        let mut at = frame.len() - rec_len;
        while let Some(rec) = head_frame(&buf[at..]) {
            let n = rec.len();
            if frame_type(rec) == Txnmsg::TYPE && n >= Txnmsg::SIZE {
                self.appmsg_in_payload(&mut buf, at + Txnmsg::SIZE, at + n);
            }
            at += n;
        }
        Cow::Owned(buf)
    }

    /// NextLibRequestId: returns the x2cli library's next request id.
    fn cli_id(&mut self) -> RequestId {
        let ret = RequestId {
            proc_id: self.cfg.proc_id,
            value: self.next_id,
        };
        self.next_id += 1;
        ret
    }

    /// Forgets held stream S: its owed sync, which ends with UASyncEndMsg why
    /// 2, its owed close, and its room mark.  A sync or close out on the
    /// connection is kept as a stray, so its answer is known.  A fetch of the
    /// stream out on the connection goes on; one not out ends at once,
    /// UAFetchEndMsg retcode 1.  An ended open left holding no stream is
    /// forgotten too.
    fn forget(&mut self, s: usize, out: &mut Output) {
        self.end_sync(s, UASyncEndMsg::why_role_ended, Reason::default(), b"", out);
        let stream = self.streams.remove(s);
        self.reindex();
        while let Some(f) = self
            .fetches
            .iter()
            .position(|f| f.sid == stream.key && !f.out)
        {
            let f = self.fetches.remove(f);
            self.reindex();
            tell(
                out,
                &UAFetchEndMsg {
                    request_id: f.id,
                    retcode: 1,
                    text: b"",
                },
            );
        }
        if stream.close_out {
            // the app's own close is told; the x2cli library's close of a
            // stream that nothing holds is told when the app removed the last
            // hold
            let told = stream.close_owed || !stream.quiet;
            self.stray_closes.push((stream.key, told));
        }
        if stream.sync_out {
            self.stray_syncs.push(stream.key);
        }
        self.room.retain(|&k| k != stream.key);
    }

    // ------------------------------------------------------------------------
    // Gateway frames.

    /// Takes a frame of type TYP from the gateway.  A frame the x2cli library
    /// does not consume reaches the app as UAGwMsg.
    fn gw_input(&mut self, typ: u32, frame: &[u8], out: &mut Output) -> Result<(), ProtocolError> {
        match typ {
            GUConnectMsg::TYPE => {
                let msg = GUConnectMsg::decode(frame).map_err(|_| ProtocolError)?;
                if self.phase != Phase::Connecting {
                    return Err(ProtocolError);
                }
                self.connect_answer(&msg, out);
            }
            GUAuthMsg::TYPE => {
                let msg = GUAuthMsg::decode(frame).map_err(|_| ProtocolError)?;
                if self.phase != Phase::Authing {
                    return Err(ProtocolError);
                }
                self.login(&msg, out);
            }
            HbMsg::TYPE => {}
            GUErrorMsg::TYPE => {
                let msg = GUErrorMsg::decode(frame).map_err(|_| ProtocolError)?;
                self.gw_error(&msg, out);
            }
            GUOpenStreamResponseMsg::TYPE => {
                let msg = GUOpenStreamResponseMsg::decode(frame).map_err(|_| ProtocolError)?;
                self.open_answer(&msg, out)?;
            }
            GUEndRequestMsg::TYPE => {
                let msg = GUEndRequestMsg::decode(frame).map_err(|_| ProtocolError)?;
                self.end_request(&msg, frame, out);
            }
            GUCloseStreamMsg::TYPE => {
                let msg = GUCloseStreamMsg::decode(frame).map_err(|_| ProtocolError)?;
                self.close_answer(&msg, out)?;
            }
            GUAckMsg::TYPE => {
                let msg = GUAckMsg::decode(frame).map_err(|_| ProtocolError)?;
                self.ack(&msg, out);
            }
            GUSyncMsg::TYPE => {
                let msg = GUSyncMsg::decode(frame).map_err(|_| ProtocolError)?;
                self.wsynced(&msg, out)?;
            }
            GUPubcreditMsg::TYPE => {
                let msg = GUPubcreditMsg::decode(frame).map_err(|_| ProtocolError)?;
                self.pubcredit(&msg, out);
            }
            Txnmsg::TYPE => {
                // a record reaches the app with the app's own type numbers
                let owned = self.appmsg_in(frame);
                let frame = &owned[..];
                let msg = Txnmsg::decode(frame).map_err(|_| ProtocolError)?;
                self.rrecv(&msg, frame, out);
            }
            GUCmdOutputMsg::TYPE => {
                // the output of an appmsg ask is the x2cli library's; any other
                // command's is the app's, one that does not decode included
                let mine = GUCmdOutputMsg::decode(frame)
                    .ok()
                    .is_some_and(|m| self.appmsg_output(&m, out));
                if !mine {
                    tell(out, &UAGwMsg { msg: frame });
                }
            }
            GUQueryRecMsg::TYPE => {
                // an answer to a query reaches the app with the app's numbers
                let owned = self.appmsg_in_query(frame);
                tell(out, &UAGwMsg { msg: &owned });
            }
            GUGapMsg::TYPE => {
                let msg = GUGapMsg::decode(frame).map_err(|_| ProtocolError)?;
                self.gap(&msg, out)?;
            }
            _ => tell(out, &UAGwMsg { msg: frame }),
        }
        Ok(())
    }

    /// Tells every holder of stream KEY in the write role (WRITE set) or the
    /// read role that the gateway refused its reopen, for REASON with TEXT:
    /// each write open as UAWriteEndMsg why 2, each read open as UAGwErrorMsg
    /// under its id, and the owed close, when it holds the role, as
    /// UAGwErrorMsg under the default id, each naming the stream.
    fn tell_refusal(
        &self,
        key: StreamId,
        write: bool,
        reason: Reason,
        text: &[u8],
        out: &mut Output,
    ) {
        let Some(s) = self.stream_of(key) else {
            return;
        };
        let stream = &self.streams[s];
        let mut ids: Vec<RequestId> = Vec::new();
        if write {
            self.tell_write_end(
                s,
                UAWriteEndMsg::why_refused,
                Closereason::default(),
                reason,
                text,
                out,
            );
        } else {
            ids.extend(stream.holders.iter().copied().filter(|&h| !self.writes(h)));
        }
        if stream.close_owed && if write { stream.cwrite } else { stream.cread } {
            ids.push(RequestId::default());
        }
        for id in ids {
            tell(
                out,
                &UAGwErrorMsg {
                    request_id: id,
                    stream_id: key,
                    reason,
                    text,
                },
            );
        }
    }

    /// Spends a sync refusal MSG, which names no stream, on a sync out: the
    /// oldest stray first, whose refusal tells nobody, and otherwise the owed
    /// sync sent first, which the refusal answers and ends with UASyncEndMsg
    /// why 1: it is no longer owed and goes out no more, and the app may sync
    /// again.  Returns false when no sync is out.
    fn refuse_sync(&mut self, msg: &GUErrorMsg, out: &mut Output) -> bool {
        if !self.stray_syncs.is_empty() {
            self.stray_syncs.remove(0);
            return true;
        }
        let Some(s) = (0..self.streams.len())
            .filter(|&s| self.streams[s].sync_out)
            .min_by_key(|&s| self.streams[s].sync_at)
        else {
            return false;
        };
        self.streams[s].sync_out = false;
        self.end_sync(s, UASyncEndMsg::why_refused, msg.reason, msg.text, out);
        true
    }

    /// A GUErrorMsg: every one reaches the app as UAGwErrorMsg, and the x2cli
    /// library goes on, except at a refused connect.  One under a reopen's id
    /// reaches each holder of the stream in the reopen's role, and the reopen's
    /// end then settles the refusal; one that says the reopen timed out reaches
    /// nobody, and the reopen's end reopens the role.  One under a fetch's id ends the fetch,
    /// and one under the default id refuses the oldest sync out, which ends
    /// with UASyncEndMsg.  One for a fetch the x2cli library ended reaches
    /// nobody.
    fn gw_error(&mut self, msg: &GUErrorMsg, out: &mut Output) {
        let mut rid = msg.request_id;
        let sid = StreamId::default();
        let mut told = true;
        let timeout = msg.reason == Reason::Request_timeout;
        if metric_id_q(rid) && rid.proc_id == self.cfg.proc_id {
            // a refusal of a metric definition, live or retired: the app hears it
            // under the definition's id, and it ends neither the client nor a
            // checkpoint
        } else if let Some(r) = self.reopen_key(msg.request_id).filter(|_| timeout) {
            // the reopen timed out, as one does while a restarted cluster's
            // partitions are still opening: the role stays, the app hears
            // nothing, and the reopen's end reopens the role again
            self.reopens.get_mut(&r).unwrap().heard = true;
            return;
        } else if let Some(r) = self.reopen_key(msg.request_id) {
            // a refused reopen reaches each open that holds the stream in the
            // reopen's role, with the stream's id, and the owed close when it
            // holds the role, under the default id; its end settles it, and
            // the owed sync's end carries the reason
            let mine = self.reopen_stream(&self.reopens[&r]);
            let reopen = self.reopens.get_mut(&r).unwrap();
            let first = !reopen.refused;
            reopen.heard = true;
            reopen.refused = true;
            reopen.reason = msg.reason;
            reopen.text = msg.text.to_vec();
            let (key, write) = (reopen.key, reopen.write);
            // the refusal of a reopen of a stream the x2cli library forgot
            // reaches nobody: no hold remains, and a stream held again since is
            // not its stream
            if let Some(s) = mine {
                if first {
                    self.streams[s].reopen_live[usize::from(write)] -= 1;
                }
                self.tell_refusal(key, write, msg.reason, msg.text, out);
                self.touch(s);
            }
            return;
        } else if self.open_of(rid).is_some_and(|o| self.opens[o].closing) {
            // the app released the open, so its id is gone
            told = false;
        } else if let Some(d) = self.dead.iter_mut().find(|d| d.id == rid) {
            // a fetch the x2cli library ended meets its own end first
            d.own = true;
            told = false;
        } else if rid.proc_id.value == 0 && self.refuse_sync(msg, out) {
            // a sync refusal spent on a stray reaches nobody; one spent on an
            // owed sync ends it with UASyncEndMsg
            told = false;
        } else if rid.value >= CLI_ID_BASE && rid.proc_id == self.cfg.proc_id {
            rid = RequestId::default();
        } else if let Some(f) = self.fetches.iter().position(|f| f.id == rid && f.out) {
            // the error ends the fetch; with the app's abort out, the abort's
            // answer still comes, and is withheld
            let f = self.fetches.remove(f);
            self.reindex();
            if f.abort.is_some() {
                self.withheld.push(rid);
            }
        }
        if told {
            tell(
                out,
                &UAGwErrorMsg {
                    request_id: rid,
                    stream_id: sid,
                    reason: msg.reason,
                    text: msg.text,
                },
            );
        }
        if matches!(msg.reason, Reason::Bad_signature | Reason::Bad_filesystem) {
            self.end(msg.reason, out);
        }
    }

    /// GUOpenStreamResponseMsg: one stream an open or a reopen selected is
    /// open.  An app open's answer makes the open a holder of the stream and
    /// grants the role its mode asks for, and the app hears UAOpenedMsg under
    /// the open's id; a reopen's answer restores its role.  A stream answered
    /// for an open the app closed takes no hold, and is closed when nothing
    /// else holds it (release_idle).  A stream that only that answer opened was
    /// never the app's, so its close is quiet.  A reopen of a stream the x2cli
    /// library forgot is closed at once.
    fn open_answer(
        &mut self,
        msg: &GUOpenStreamResponseMsg,
        out: &mut Output,
    ) -> Result<(), ProtocolError> {
        if let Some(r) = self.reopen_key(msg.request_id) {
            let mine = self.reopen_stream(&self.reopens[&r]);
            let reopen = self.reopens.get_mut(&r).unwrap();
            reopen.answered = true;
            let (key, write) = (reopen.key, reopen.write);
            match mine {
                // the answer reaches the app under the first open that still
                // holds the stream through the role.  With only the owed close
                // holding the role, it opens the role and tells the app
                // nothing; with nothing holding it, it grants nothing, and the
                // role lapses at the reopen's end
                Some(s) => {
                    let first = self.streams[s]
                        .holders
                        .iter()
                        .copied()
                        .find(|&h| self.writes(h) == write);
                    let grant = if self.needed(s, write) {
                        Answers::Role
                    } else {
                        Answers::Nothing
                    };
                    self.opened(s, first, write, grant, true, msg, out);
                }
                None => self.stray_close(key, msg.stream_id, out),
            }
            return Ok(());
        }
        let o = self
            .open_of(msg.request_id)
            .filter(|&o| self.opens[o].out)
            .ok_or(ProtocolError)?;
        let (id, closing, write) = (
            self.opens[o].id,
            self.opens[o].closing,
            self.opens[o].mode != Openmode::read,
        );
        let key = key_of(msg.stream_id);
        let s = match self.stream_of(key) {
            Some(s) => s,
            None => {
                self.streams.push(Stream {
                    key,
                    holders: Vec::new(),
                    write: false,
                    read: false,
                    handle: msg.stream_id,
                    next: 0,
                    name: msg.name.to_vec(),
                    wmode: Openmode::lane,
                    wreplica: REPLICA_DEFAULT,
                    live: false,
                    wlive: false,
                    gk: false,
                    sync_owed: false,
                    sync_out: false,
                    sync_at: 0,
                    close_owed: false,
                    close_out: false,
                    cread: false,
                    cwrite: false,
                    // a stream that only a released open's answer opened was
                    // never the app's, so the x2cli library's close of it is
                    // quiet
                    quiet: closing,
                    reopen_out: [0; 2],
                    reopen_live: [0; 2],
                    unsettled: false,
                    waiting: false,
                    serial: self.nserial,
                });
                self.nserial += 1;
                self.stream_at.insert(key.value, self.streams.len() - 1);
                self.streams.len() - 1
            }
        };
        self.opens[o].answered.push(key);
        if closing {
            // a released open's answer takes no hold, grants nothing and
            // reaches the app under no id.  It still opens its role on the
            // connection while the role has not lapsed, so the owed sync and
            // close go out, and the gateway holds the stream open, so a close
            // follows once nothing holds it
            self.opened(s, None, write, Answers::Kept, false, msg, out);
            return Ok(());
        }
        // an open that held the stream before is answered again after a lost
        // connection: the app hears a reopen
        let reopen = self.streams[s].holders.contains(&id);
        if !reopen {
            self.streams[s].holders.push(id);
        }
        if write && !self.streams[s].write {
            let (mode, replica) = (self.opens[o].mode, self.opens[o].replica);
            let stream = &mut self.streams[s];
            stream.wmode = mode;
            stream.wreplica = replica;
        }
        self.opened(s, Some(id), write, Answers::Role, reopen, msg, out);
        Ok(())
    }

    /// Closes the stream KEY, which the gateway opened under HANDLE for an open
    /// the x2cli library no longer carries, and remembers the close as a stray,
    /// quiet. A close of the stream already out takes the stream, one close at
    /// a time.
    fn stray_close(&mut self, key: StreamId, handle: StreamId, out: &mut Output) {
        if self.stray_closes.iter().any(|&(k, _)| k == key) {
            return;
        }
        let id = self.cli_id();
        send(
            out,
            &UGCloseStreamMsg {
                request_id: id,
                stream_id: handle,
            },
        );
        self.stray_closes.push((key, false));
    }

    /// Model actions AnswerApp and AnswerReopen, and StreamReread: held stream
    /// S was answered on the connection in the write role when WRITE is set and
    /// the read role otherwise, with the answer MSG.  The gateway now holds the
    /// stream open.  GRANT says what the answer does for its role: a granted
    /// role is held by the owed close too, and is open on the connection, as is
    /// a kept role the x2cli library still holds.  A write answer sets the
    /// write handle and the write role's next position, its eof, and a read
    /// answer sets the handle while the x2cli library holds no write role. What
    /// waits for the stream goes out with the answer: its fetch from the
    /// position consumed, its owed sync once the write role is open, and its
    /// owed close, which waits while the sync does (follow), all ahead of the
    /// UAOpenedMsg under the app's open ID, which says a REOPEN when the open
    /// held the stream before, and says WRITE; an answer under no id sends
    /// none.
    #[allow(clippy::too_many_arguments)]
    fn opened(
        &mut self,
        s: usize,
        id: Option<RequestId>,
        write: bool,
        grant: Answers,
        reopen: bool,
        msg: &GUOpenStreamResponseMsg,
        out: &mut Output,
    ) {
        let stream = &mut self.streams[s];
        stream.gk = true;
        stream.name = msg.name.to_vec();
        let held = if write { stream.write } else { stream.read };
        let open = grant == Answers::Role || (grant == Answers::Kept && held);
        let grant = grant == Answers::Role;
        if open {
            if write {
                let wlive = stream.wlive;
                // the gateway grants the read role with every open, so a
                // write answer opens the read role too
                stream.write = true;
                stream.wlive = true;
                stream.cwrite |= grant && stream.close_owed;
                stream.read = true;
                stream.live = true;
                stream.cread |= grant && stream.close_owed;
                stream.handle = msg.stream_id;
                // an answer for a write role already open on the connection
                // may come from an eof query that misses records sent since,
                // so only the answer that grants the role sets the next
                // position
                if !wlive {
                    stream.next = msg.end_seq;
                }
            } else {
                stream.read = true;
                stream.live = true;
                stream.cread |= grant && stream.close_owed;
                if !stream.write {
                    stream.handle = msg.stream_id;
                }
            }
        }
        let key = stream.key;
        self.reread(s, out);
        self.follow(s, out);
        let Some(id) = id else {
            return;
        };
        tell(
            out,
            &UAOpenedMsg {
                request_id: id,
                stream_id: key,
                eof: msg.end_seq,
                beg_seq: msg.beg_seq,
                part_beg_seq: msg.part_beg_seq,
                single: msg.single,
                reopen,
                write,
                name: msg.name,
            },
        );
    }

    /// StreamReread: sends the fetch the x2cli library carries for held stream
    /// S from the position consumed.  It goes with the first answer that opens
    /// the stream on the connection, whichever role the answer is for, once no
    /// reopen of the read role is out: the end of that reopen sends it, or ends
    /// it with retcode 1 when refused.
    fn reread(&mut self, s: usize, out: &mut Output) {
        let key = self.streams[s].key;
        if let Some(&f) = self.fetch_at.get(&key.value)
            && !self.fetches[f].out
            && self.phase == Phase::Up
            && self.streams[s].live
            && self.streams[s].reopen_out[0] == 0
        {
            self.send_fetch(f, out);
        }
    }

    /// StreamFollow: sends what waits for held stream S to open on the
    /// connection, after an answer or a reopen's end settled its roles: its
    /// owed sync once the write role is open, then the app's owed close, which
    /// waits while the sync does (sync_waits).  Each goes out once per
    /// connection, so every answer and every end may call this.
    fn follow(&mut self, s: usize, out: &mut Output) {
        if self.ready(s) && self.streams[s].sync_owed && !self.streams[s].sync_out {
            self.send_sync(s, out);
        }
        if self.close_ready(s)
            && self.streams[s].close_owed
            && !self.streams[s].close_out
            && !self.sync_waits(s)
        {
            self.send_close(s, out);
        }
    }

    /// GUEndRequestMsg.  The end of an app open completes it with UAOpenEndMsg,
    /// except for an open the app closed.  The end of a reopen is withheld, and
    /// a reopen the gateway refused, or that opened nothing, drops its role.
    /// Every open's and reopen's end settles the roles (settle_touched).  The
    /// end of a fetch ends it with UAFetchEndMsg, and the ends of a fetch the
    /// x2cli library ended reach nobody.  An end the x2cli library does not
    /// track reaches the app as UAGwMsg: the end of a query, a command, a
    /// watch, or an abort of one.
    fn end_request(&mut self, msg: &GUEndRequestMsg, frame: &[u8], out: &mut Output) {
        let rid = msg.request_id;
        if self.appmsg_end(msg, out) {
            // the end of an appmsg ask is the x2cli library's
        } else if self.metric_end(msg) {
            // the answer to the metric settle request reaches the app as every end does
            tell(out, &UAGwMsg { msg: frame });
        } else if let Some(w) = self.withheld.iter().position(|&w| w == rid) {
            self.withheld.remove(w);
        } else if let Some(d) = self.dead.iter().position(|d| d.id == rid) {
            // a fetch the x2cli library ended: its own end, an error or retcode
            // 0, comes ahead of the abort's answer; retcode 1 is the abort
            // ending it live, and nothing follows
            if msg.retcode == 1 || self.dead[d].own {
                self.dead.remove(d);
            } else {
                self.dead[d].own = true;
            }
        } else if let Some(r) = self.reopen_key(rid) {
            let r = self.reopens.remove(&r).unwrap();
            // the end of a reopen of a stream the x2cli library forgot touches
            // no stream, a stream held again under its key included
            if let Some(s) = self.reopen_stream(&r) {
                let role = usize::from(r.write);
                self.streams[s].reopen_out[role] -= 1;
                if !r.refused {
                    self.streams[s].reopen_live[role] -= 1;
                }
                // a reopen that ends without answering and without an error
                // is a refusal too, told to the role's holders here; reopening
                // it again would loop for as long as the gateway answers with
                // nothing
                if !r.heard && !r.answered {
                    self.tell_refusal(r.key, r.write, Reason::Bad_stream_name, msg.text, out);
                    self.drop_role(r.key, r.write, Reason::Bad_stream_name, msg.text, out);
                } else if r.refused {
                    self.drop_role(r.key, r.write, r.reason, &r.text, out);
                }
                // the end settles its own stream, and every other one whose
                // holds or answerers changed since the last settle
                if let Some(s) = self.stream_of(r.key) {
                    // the fetch waits for the read reopen's end; a refused write
                    // reopen dropped the owed sync, so the close behind it goes
                    // out now (sync_waits)
                    self.reread(s, out);
                    self.follow(s, out);
                    self.touch(s);
                }
            }
            self.settle_touched(out);
        } else if let Some(o) = self.open_of(rid).filter(|&o| self.opens[o].out) {
            let role = usize::from(self.opens[o].mode != Openmode::read);
            self.nanswer[role] -= 1;
            self.opens[o].ended = true;
            for key in std::mem::take(&mut self.opens[o].answered) {
                if let Some(s) = self.stream_of(key) {
                    self.touch(s);
                }
            }
            if self.nanswer[role] == 0 {
                self.wake_waiting();
            }
            if self.opens[o].closing {
                self.opens.remove(o);
                self.reindex();
                self.settle_touched(out);
            } else {
                self.opens[o].out = false;
                tell(
                    out,
                    &UAOpenEndMsg {
                        request_id: rid,
                        retcode: msg.retcode,
                        text: msg.text,
                    },
                );
                self.settle_touched(out);
            }
        } else if let Some(f) = self.fetches.iter().position(|f| f.id == rid && f.out) {
            let f = self.fetches.remove(f);
            self.reindex();
            tell(
                out,
                &UAFetchEndMsg {
                    request_id: rid,
                    retcode: msg.retcode,
                    text: msg.text,
                },
            );
            if f.abort.is_some() && msg.retcode == 0 {
                self.withheld.push(rid);
            }
        } else {
            tell(out, &UAGwMsg { msg: frame });
        }
    }

    /// Refusal, FOpenstream.refused: the reopen of the write role (WRITE set)
    /// or the read role of held stream KEY was refused, or opened nothing.
    /// Every holder of the stream in that role loses its hold, the owed close
    /// among them, and the role lapses.  The refusal completes an owed close
    /// that held nothing else, and a stream left with no reader ends its
    /// fetch.  The owed sync's end carries the refusal's REASON and TEXT.  The
    /// caller settles the stream afterwards.
    fn drop_role(
        &mut self,
        key: StreamId,
        write: bool,
        reason: Reason,
        text: &[u8],
        out: &mut Output,
    ) {
        let Some(s) = self.stream_of(key) else {
            return;
        };
        let lost: Vec<RequestId> = self.streams[s]
            .holders
            .iter()
            .copied()
            .filter(|&h| self.writes(h) == write)
            .collect();
        self.streams[s].holders.retain(|h| !lost.contains(h));
        self.streams[s].quiet = true;
        self.touch(s);
        if write {
            self.drop_write(s, reason, text, out);
        } else {
            self.drop_read(s);
        }
        self.close_done(s);
        if !write {
            // a fetch belongs to the read holders, so it ends with them; the
            // write holders keep the stream
            self.end_fetches(key, out);
        }
    }

    /// KillFetch: ends and forgets every fetch of held stream KEY, each with
    /// UAFetchEndMsg retcode 1.  A fetch out on the connection is aborted
    /// there, unless the app's abort is out already, and the x2cli library
    /// drops everything that still arrives for it: records, gaps, errors and
    /// ends.
    fn end_fetches(&mut self, key: StreamId, out: &mut Output) {
        while let Some(f) = self.fetches.iter().position(|f| f.sid == key) {
            let f = self.fetches.remove(f);
            self.reindex();
            let live = f.out && self.phase == Phase::Up;
            if live && f.abort.is_none() {
                send(
                    out,
                    &UGEndRequestMsg {
                        request_id: f.id,
                        text: b"",
                    },
                );
            }
            if live {
                self.dead.push(Dead {
                    id: f.id,
                    own: false,
                });
            }
            tell(
                out,
                &UAFetchEndMsg {
                    request_id: f.id,
                    retcode: 1,
                    text: b"",
                },
            );
        }
    }

    /// GUCloseStreamMsg, which names the real stream id and no request.  A
    /// userreq close answers the close out on the stream, and the app hears
    /// UAClosedMsg; every hold ends.  Any other reason is the gateway ending a
    /// role on its own, and each write holder hears UAWriteEndMsg: preempted
    /// ends every hold and both roles, the app hears UAClosedMsg too, and the
    /// x2cli library forgets the stream; revoked, deleted and partclose end the
    /// write role, whose holders lose their hold, and the stream stays held for
    /// its read holders.  A gateway close that ends the last hold completes the
    /// app's owed close, and the userreq answer of a close that was out still
    /// reaches the app.  An involuntary close of a stream or role the x2cli
    /// library does not hold is dropped.  A userreq close with no close out is
    /// a protocol error.
    fn close_answer(
        &mut self,
        msg: &GUCloseStreamMsg,
        out: &mut Output,
    ) -> Result<(), ProtocolError> {
        let userreq = msg.reason == Closereason::userreq;
        let preempted = msg.reason == Closereason::preempted;
        let s = self
            .streams
            .iter()
            .position(|s| names(s.key, msg.stream_id) && (s.close_out || !userreq));
        let closed = UAClosedMsg {
            stream_id: s.map_or(StreamId::default(), |s| self.streams[s].key),
            reason: msg.reason,
        };
        match s {
            // a preempt reaches the app when the x2cli library holds a role
            Some(s)
                if userreq || (preempted && (self.streams[s].write || self.streams[s].read)) =>
            {
                if !userreq {
                    self.tell_write_end(
                        s,
                        UAWriteEndMsg::why_closed,
                        msg.reason,
                        Reason::default(),
                        b"",
                        out,
                    );
                }
                let stream = &mut self.streams[s];
                stream.close_out &= !userreq;
                stream.close_owed &= !userreq;
                stream.quiet |= !userreq;
                self.end_holds(s, out);
                tell(out, &closed);
                self.release_idle(out);
            }
            Some(s) if self.streams[s].write => {
                // the gateway still holds the stream open for reading, so a
                // stream left with no hold is closed, quietly
                self.tell_write_end(
                    s,
                    UAWriteEndMsg::why_closed,
                    msg.reason,
                    Reason::default(),
                    b"",
                    out,
                );
                self.end_write_role(s, out);
                self.release_idle(out);
            }
            // a preempt of a stream the x2cli library holds no role on reaches
            // nobody, and the gateway no longer holds it open, so the x2cli
            // library owes it no close
            Some(s) if preempted => self.streams[s].gk = false,
            Some(_) => {}
            None if userreq => {
                let c = self
                    .stray_closes
                    .iter()
                    .position(|&(k, _)| names(k, msg.stream_id))
                    .ok_or(ProtocolError)?;
                let (key, told) = self.stray_closes.remove(c);
                // the gateway handled a close of the stream, which ends every
                // hold on it, whatever close the x2cli library counts it
                // against: an open answered after the close went out holds it
                // no more
                if let Some(s) = self.stream_of(key) {
                    self.end_holds(s, out);
                }
                if told {
                    tell(
                        out,
                        &UAClosedMsg {
                            stream_id: key,
                            reason: msg.reason,
                        },
                    );
                }
                self.release_idle(out);
            }
            None => {}
        }
        Ok(())
    }

    /// The gateway closed held stream S outright: every hold on it ends, both
    /// roles go, and the gateway holds it open no more.  An owed close that
    /// held nothing else is complete.  The stream stays while something out
    /// could answer it again, so a later answer keeps what the stream knew of
    /// who removed its holds; the caller drops it otherwise (release_idle).
    fn end_holds(&mut self, s: usize, out: &mut Output) {
        self.streams[s].holders.clear();
        self.touch(s);
        self.drop_write(s, Reason::default(), b"", out);
        self.drop_read(s);
        self.streams[s].gk = false;
        self.close_done(s);
    }

    /// The gateway took the write role of held stream S: its write holders lose
    /// their hold, the owed close its hold through the role, and the role goes
    /// with its owed sync and its room mark.  The read holders keep the
    /// stream; the caller closes or drops a stream left with none.
    fn end_write_role(&mut self, s: usize, out: &mut Output) {
        let lost: Vec<RequestId> = self.streams[s]
            .holders
            .iter()
            .copied()
            .filter(|&h| self.writes(h))
            .collect();
        self.streams[s].holders.retain(|h| !lost.contains(h));
        self.streams[s].quiet = true;
        self.touch(s);
        self.drop_write(s, Reason::default(), b"", out);
        self.close_done(s);
    }

    /// GUAckMsg.  Under the app's request id it answers a PublishAck:
    /// UAAckedMsg on Success, UARejectedMsg with beg 0 otherwise.
    /// Under the default request id it refuses a Seqmsg, and UARejectedMsg
    /// names the refused seqno.  The gateway's eof stays below that record, so
    /// the write role's next position falls back to it, and a publish past it
    /// is refused until the producer replays.
    fn ack(&mut self, msg: &GUAckMsg, out: &mut Output) {
        let s = self
            .streams
            .iter()
            .position(|s| names(s.key, msg.stream_id));
        let key = s.map_or(stream_of(msg.stream_id), |s| self.streams[s].key);
        let seqmsg = msg.request_id.proc_id.value == 0;
        if let (Some(s), true, false) = (s, seqmsg, msg.reason == Reason::Success) {
            let stream = &mut self.streams[s];
            stream.next = stream.next.min(msg.beg_seq);
        }
        // a publish with an ack leaves the write role's next position alone:
        // the gateway's counter of sequenced publishes, which the position
        // follows, moves only on an accepted Seqmsg
        if msg.reason == Reason::Success {
            tell(
                out,
                &UAAckedMsg {
                    request_id: msg.request_id,
                    stream_id: key,
                    beg: msg.beg_seq,
                    end: msg.end_seq,
                },
            );
        } else {
            let seq = if seqmsg { msg.beg_seq } else { 0 };
            tell(
                out,
                &UARejectedMsg {
                    request_id: msg.request_id,
                    stream_id: key,
                    beg: seq,
                    reason: msg.reason,
                },
            );
        }
    }

    /// Model action WSynced: the gateway answers the syncs of a stream in the
    /// order it got them, so GUSyncMsg is spent on the oldest sync out on its
    /// stream.  A stray, the sync of a write role that ended, is older than
    /// the owed sync, and its answer is dropped; the owed sync's answer reaches
    /// the app as UASyncEndMsg why 0 with the eof.  One with no sync out is a
    /// protocol error.
    fn wsynced(&mut self, msg: &GUSyncMsg, out: &mut Output) -> Result<(), ProtocolError> {
        if let Some(c) = self
            .stray_syncs
            .iter()
            .position(|&k| names(k, msg.stream_id))
        {
            self.stray_syncs.remove(c);
            return Ok(());
        }
        if let Some(s) = self
            .streams
            .iter()
            .position(|s| names(s.key, msg.stream_id) && s.sync_out)
        {
            let stream = &mut self.streams[s];
            stream.sync_owed = false;
            stream.sync_out = false;
            tell(
                out,
                &UASyncEndMsg {
                    stream_id: stream.key,
                    eof: msg.eof,
                    why: UASyncEndMsg::why_answered,
                    reason: Reason::default(),
                    text: b"",
                },
            );
            return Ok(());
        }
        Err(ProtocolError)
    }

    /// In_GUPubcreditMsg: the first limit on a partition makes the grant, with
    /// the count at zero and the limit as the window.  A later one raises the
    /// limit, and a raise sends UAPubRoomMsg for each stream of the partition
    /// marked by a refusal, in the order marked, and clears the marks.
    fn pubcredit(&mut self, msg: &GUPubcreditMsg, out: &mut Output) {
        let part = part_of(msg.stream_id).value;
        let raised = match self.grants.iter_mut().find(|g| g.part == part) {
            Some(g) if msg.maxbyte > g.limit => {
                g.limit = msg.maxbyte;
                true
            }
            Some(_) => false,
            None => {
                self.grants.push(Grant {
                    part,
                    limit: msg.maxbyte,
                    window: msg.maxbyte,
                    count: 0,
                    asked: None,
                });
                false
            }
        };
        if raised {
            let mut kept = Vec::new();
            for key in std::mem::take(&mut self.room) {
                if part_of(key).value == part {
                    tell(out, &UAPubRoomMsg { stream_id: key });
                } else {
                    kept.push(key);
                }
            }
            self.room = kept;
        }
    }

    /// Model action RRecv (In_Txnmsg): every fetch out whose stream id is one
    /// of the record's three axes, and whose position consumed the record
    /// covers on that axis, takes the record.  Each hears UARecordsMsg with its
    /// own id, the whole Txnmsg FRAME and the count of leading messages it
    /// already delivered (skip), and its position moves past the record's
    /// messages.  A fetch at its end takes no more.  A record no fetch
    /// takes is dropped: it is a copy of one delivered already.
    fn rrecv(&mut self, msg: &Txnmsg, frame: &[u8], out: &mut Output) {
        let nmsg = msg.nmsg as u64;
        for f in &mut self.fetches {
            if !f.out || f.pos >= f.end {
                continue;
            }
            let seq = axis_seq(msg, f.sid);
            if seq != SEQ_NONE && seq <= f.pos && f.pos < seq.saturating_add(nmsg) {
                let skip = (f.pos - seq) as u32;
                f.pos = seq + nmsg;
                tell(
                    out,
                    &UARecordsMsg {
                        request_id: f.id,
                        skip,
                        txnmsg: frame,
                    },
                );
            }
        }
    }

    /// In_GapMsg: the positions [beg, end) of a fetch out hold no record for its
    /// reader, since retention freed them or the reader may not read their keys.
    /// The app hears UAGapMsg, and a position consumed inside the gap moves to its
    /// end.  A gap under an id that names no fetch out is a protocol error.
    fn gap(&mut self, msg: &GUGapMsg, out: &mut Output) -> Result<(), ProtocolError> {
        // a gap of a fetch the x2cli library ended reaches nobody
        if self.dead.iter().any(|d| d.id == msg.request_id) {
            return Ok(());
        }
        let f = self
            .fetches
            .iter_mut()
            .find(|f| f.id == msg.request_id && f.out)
            .ok_or(ProtocolError)?;
        let (beg, end) = (msg.beg.value, msg.end.value);
        if beg <= f.pos && f.pos < end {
            f.pos = end;
        }
        tell(
            out,
            &UAGapMsg {
                request_id: msg.request_id,
                stream_id: msg.stream_id,
                beg,
                end,
            },
        );
        Ok(())
    }

    // ------------------------------------------------------------------------
    // Connection loss.

    /// Model action Lose: the connection is gone with every answer it owed. The
    /// app hears UADisconnectedMsg.  Every held stream is closed on the
    /// gateway; its owed sync and close stay owed and go out when it opens
    /// again, and the answers of syncs and closes that were out are lost.  A
    /// refusal whose end never came is settled.  A released open is gone, and a
    /// stream nothing holds or could answer is dropped.  A fetch on a stream
    /// the x2cli library forgot ends retcode 1, and so does one whose abort was
    /// out; one whose range is delivered ends retcode 0; the rest go out again
    /// with their streams.  An open the gateway had not ended goes out again at
    /// the next login, unless the app closed it.  Pubcredit grants and room
    /// marks die, and so does everything else the connection carried.
    fn lose(&mut self, out: &mut Output) {
        tell(out, &UADisconnectedMsg {});
        self.metric_up = false;
        self.phase = Phase::Waiting;
        for s in &mut self.streams {
            s.live = false;
            s.wlive = false;
            s.gk = false;
            s.sync_out = false;
            s.close_out = false;
            s.reopen_out = [0; 2];
            s.reopen_live = [0; 2];
        }
        self.opens.retain(|o| !o.closing);
        for o in &mut self.opens {
            o.answered.clear();
        }
        self.reindex();
        for (_, r) in std::mem::take(&mut self.reopens) {
            if r.refused && self.reopen_stream(&r).is_some() {
                self.drop_role(r.key, r.write, r.reason, &r.text, out);
            }
        }
        // a stream with no hold, no owed close and no role needs no close once
        // the connection is gone; one that keeps a role waits for the login,
        // which works the roles out again
        while let Some(s) = self
            .streams
            .iter()
            .position(|s| s.holders.is_empty() && !s.close_owed && !s.write && !s.read)
        {
            self.forget(s, out);
        }
        let mut kept = Vec::new();
        for mut f in std::mem::take(&mut self.fetches) {
            let held = self.stream_at.contains_key(&f.sid.value);
            let retcode = if !held || f.abort.is_some() {
                Some(1)
            } else if f.pos >= f.end {
                Some(0)
            } else {
                None
            };
            match retcode {
                Some(retcode) => tell(
                    out,
                    &UAFetchEndMsg {
                        request_id: f.id,
                        retcode,
                        text: f.abort.as_deref().unwrap_or(b""),
                    },
                ),
                None => {
                    f.out = false;
                    kept.push(f);
                }
            }
        }
        self.fetches = kept;
        self.reindex();
        for o in &mut self.opens {
            o.out = false;
        }
        self.dead.clear();
        self.grants.clear();
        self.room.clear();
        self.stray_closes.clear();
        self.stray_syncs.clear();
        self.withheld.clear();
        self.hb_on = false;
    }
}
