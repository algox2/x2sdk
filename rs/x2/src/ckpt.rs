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
// Source: rs/x2/src/ckpt.rs
//

//! The checkpoint reader: a reader that resumes from the cut its last
//! checkpoint recorded, reads its inputs into a state, emits records on its
//! outputs, and takes a new checkpoint at positions the input determines.
//!
//! [`Ckpt`] is lib_x2cli's checkpoint sequence (cpp/lib_x2cli/ckpt.cpp), and
//! each function's comment names the lib_x2cli function it stands for.  The
//! x2cli contract leaves checkpoints to the layer above open, read and write,
//! so Ckpt is a type that runs in the loop beside the app (txt/rule/sdk.md).
//! It makes every request through the [`Client`] and learns every answer from
//! the events, and it is the loop's handler: the app implements [`CkptApp`],
//! whose methods stand for lib_x2cli's h_ckpt_* hooks.
//!
//! The sequence runs as five phases, each ending when the gateway answers the
//! step it waits for:
//! resume  -- the open of `<cut>/` collects the components the cut names
//! resolve -- each input and the state stream is opened for read, to learn its id
//! snap    -- the snapshot is fetched and handed to [`CkptApp::state`] up to its terminator
//! write   -- each output and the state stream is opened for append
//! fold    -- the input is handed to [`CkptApp::input`], and a checkpoint is
//!            taken when the app or an x2.SnapReqMsg asks
//!
//! Every position the reader writes follows from its input.  An output record
//! goes at the reader's own count of what it emitted there, and a snapshot goes
//! on the state stream at the count the restored snapshot left.  So a restart
//! that reads the input again writes each record where it was, and the gateway
//! drops the repeats.  A lost connection ends the session's book: the reader
//! lets go of its opens and fetches, [`CkptApp::reset`] empties the app's
//! state, and the next login resumes from the cut, as a restart does.
//!
//! The reader holds one cut entry, one state stream, and the inputs and outputs
//! it was made with.  Its inputs ride one partition, and every fetch reads at
//! the acklevel the cluster promises.  It is never a member of a shared cut, a
//! hot-warm twin or a shadow, and [`CkptApp::snap`] writes the whole state in
//! one call.

use std::error::Error as StdError;
use std::fmt;

use x2gen::Encode;
use x2gen::algo::{SeqType, Smallstr100};
use x2gen::x2::{
    Cutcomp, EpochEof, FetchFlags, GUEndRequestMsg, GUEofMsg, KeyedMsg, Openmode, Reason,
    RequestId, SnapBegMsg, SnapEndMsg, SnapInMsg, SnapOutMsg, SnapReqMsg, StreamId, Txnmsg,
    UAGwErrorMsg, UAOpenedMsg, UARecordsMsg, UGCutMsg, UGStampMsg, UGWatchMsg, Watchtype,
    Watchverb,
};

use crate::record::{Rec, messages};
use crate::signal::{SIGINT, SIGTERM};
use crate::streamid::{SEQ_NONE, axis_seq, log_of};
use crate::x2cli::metric_id_q;
use crate::{Client, Error, Event, Feed, Handler, Input, Options, TAIL, raw_record};

/// The key of the map record, the cut's components that the state stream keeps
/// behind each snapshot (x2::CutMapKey).
const MAP_KEY: &[u8] = b"offset";

/// The phases of the sequence (lib_x2cli.Ckptphase).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Phase {
    Resume,
    Resolve,
    Snap,
    Write,
    Fold,
}

/// The app of a checkpoint reader: lib_x2cli's h_ckpt_* hooks.  Each method
/// runs on the loop's thread, and makes its requests through the [`CkptCx`]
/// it is handed.
pub trait CkptApp {
    /// Takes one input message REC of the input [`CkptCx::stream`] names
    /// (h_ckpt_input).  It may emit and ask for a checkpoint.
    fn input(&mut self, cx: &mut CkptCx<'_>, rec: &Rec<'_>);

    /// Writes the whole state with [`CkptCx::publish_snap`] (h_ckpt_snap).
    fn snap(&mut self, cx: &mut CkptCx<'_>);

    /// Takes one state record REC of the restored snapshot (h_ckpt_state).
    fn state(&mut self, rec: &Rec<'_>);

    /// Empties the state at the start of every resume, and returns true
    /// (h_ckpt_reset).  The default empties nothing and returns false; then a
    /// lost connection ends the run with [`CkptError`], and a restart resumes
    /// from the cut.
    fn reset(&mut self) -> bool {
        false
    }

    /// Takes lib_x2cli's log line TAG (ckpt_resume, ckpt_take and the rest)
    /// with ATTRS.  The default drops it.
    fn log(&mut self, tag: &str, attrs: &[(&str, String)]) {
        let _ = (tag, attrs);
    }
}

/// The error a checkpoint reader ends its run with when it must not take or
/// restore a checkpoint.  TAG is lib_x2cli's name for the condition,
/// ckpt_no_state for example, and the text says what the operator changes.
/// Restart the reader once the condition is fixed, and it resumes from the
/// last cut.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct CkptError {
    pub tag: String,
    pub text: String,
}

impl fmt::Display for CkptError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.text)
    }
}

impl StdError for CkptError {}

/// The reader ended its run; the step that returns it does nothing further.
struct Halt;

type Step = Result<(), Halt>;

/// A stream the reader declared (lib_x2cli.FCkptstream): an input, an output or
/// the state stream.  NAME is the path it was declared by.  SID is the id an
/// open answered, None until then.  RESUME is where an input is read from and
/// where the cursor of an output or the state stream starts, and PART_RESUME the
/// lowest partition position the stream still needs.  INCUT says the cut names
/// the stream, NEXT is the write cursor, and WOPEN says the append open
/// answered.  FETCH names an input's fetch.  FRONTIER is the source stamp of an
/// output's next record as (epoch, eof), and STAMP_SENT the last one the
/// session heard.
struct Stream {
    name: String,
    sid: Option<StreamId>,
    resume: u64,
    part_resume: u64,
    incut: bool,
    next: u64,
    wopen: bool,
    fetch: Option<RequestId>,
    frontier: (u64, u64),
    stamp_sent: (u64, u64),
}

impl Stream {
    fn new(name: &str) -> Stream {
        Stream {
            name: name.to_string(),
            sid: None,
            resume: 0,
            part_resume: 0,
            incut: false,
            next: 0,
            wopen: false,
            fetch: None,
            frontier: (0, 0),
            stamp_sent: (0, 0),
        }
    }

    /// Forgets what a session taught: the id, the positions and the frontier.
    /// The name stays.
    fn clear(&mut self) {
        *self = Stream::new(&std::mem::take(&mut self.name));
    }

    /// Returns the id an open answered; the reader asks only once it has one.
    fn id(&self) -> StreamId {
        self.sid.unwrap_or_default()
    }
}

/// A declaration: the state stream, or an input or output by its index.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Which {
    State,
    In(usize),
    Out(usize),
}

/// A cut held until its snapshot settles: the components, and the state
/// stream's position past the snapshot's terminator.
type Seal = (Vec<u8>, u64);

/// The book of a checkpoint reader: its declarations and what each session
/// taught it (lib_x2cli.FCkpt).
struct Book {
    cut: String,
    state: Stream,
    ins: Vec<Stream>,
    outs: Vec<Stream>,
    /// The input whose record the app's input method holds (FCkpt.c_cur).
    cur: Option<usize>,
    n_state_drop: u64,
    n_refused: u64,
    failed: bool,
    sig_stop: bool,
    leaving: bool,
    acklevel: u8,
    n_login: u64,
    connected: bool,
    /// The app's reset emptied its state (h_ckpt_reset installed).
    resettable: bool,
    phase: Option<Phase>,
    /// (sid, seq, part_seq) of each stream the cut names.
    comps: Vec<(StreamId, u64, u64)>,
    /// The position x2.SnapOutMsg gave each output, by id.
    snapouts: Vec<(StreamId, u64)>,
    /// The cuts sent and not answered.
    cut_req: Vec<RequestId>,
    /// This session's opens.
    opens: Vec<RequestId>,
    /// The declaration whose open is out, and its request id.
    pending: Option<(Which, RequestId)>,
    resume_rid: Option<RequestId>,
    snap_rid: Option<RequestId>,
    /// The id the snapshot is fetched from.
    snap_from: Option<StreamId>,
    snap_beg: u64,
    settle_level: u64,
    /// The oldest held cut, and the newest held cut after it.
    seal_wait: Option<Seal>,
    seal_next: Option<Seal>,
    watch_rid: Option<RequestId>,
    /// The writers whose stop sync is out.
    syncs: Vec<StreamId>,
    in_input: bool,
    in_snap: bool,
}

/// A checkpoint reader of one cut entry, which writes its snapshots on one
/// state stream, reads its inputs and emits on its outputs, with APP taking
/// the hooks.  Call [`Ckpt::run`]; from the app's methods, call the
/// [`CkptCx`] they are handed.
pub struct Ckpt<A: CkptApp> {
    pub app: A,
    book: Book,
    stop_in: Option<Input<Ckpt<A>>>,
    stop_feed: Feed<()>,
}

/// The app's handle on the reader during one of its methods.
pub struct CkptCx<'a> {
    book: &'a mut Book,
    c: &'a mut Client,
}

impl<A: CkptApp + 'static> Ckpt<A> {
    /// Returns a reader of the cut entry CUT, which writes its snapshots on
    /// the stream STATE, reads the streams INPUTS and emits on the streams
    /// OUTPUTS, with APP taking the hooks.
    pub fn new(cut: &str, state: &str, inputs: &[&str], outputs: &[&str], app: A) -> Ckpt<A> {
        let (stop_in, stop_feed) = Input::queue(
            |ck: &mut Ckpt<A>, c: &mut Client, ()| ck.on_stop(c),
            |_, _| {},
        );
        Ckpt {
            app,
            book: Book {
                cut: cut.to_string(),
                state: Stream::new(state),
                ins: inputs.iter().map(|n| Stream::new(n)).collect(),
                outs: outputs.iter().map(|n| Stream::new(n)).collect(),
                cur: None,
                n_state_drop: 0,
                n_refused: 0,
                failed: false,
                sig_stop: false,
                leaving: false,
                acklevel: 0,
                n_login: 0,
                connected: false,
                resettable: false,
                phase: None,
                comps: Vec::new(),
                snapouts: Vec::new(),
                cut_req: Vec::new(),
                opens: Vec::new(),
                pending: None,
                resume_rid: None,
                snap_rid: None,
                snap_from: None,
                snap_beg: 0,
                settle_level: 0,
                seal_wait: None,
                seal_next: None,
                watch_rid: None,
                syncs: Vec::new(),
                in_input: false,
                in_snap: false,
            },
            stop_in: Some(stop_in),
            stop_feed,
        }
    }

    /// Returns the handle that asks the run to stop from any thread, as
    /// SIGTERM does.
    pub fn stopper(&self) -> CkptStop {
        CkptStop {
            feed: self.stop_feed.clone(),
        }
    }

    /// Returns the count of state records that arrived after the snapshot
    /// ended.
    pub fn n_state_drop(&self) -> u64 {
        self.book.n_state_drop
    }

    /// Returns the count of cuts the writer refused.
    pub fn n_refused(&self) -> u64 {
        self.book.n_refused
    }

    /// Returns the count of logins of the run.
    pub fn n_login(&self) -> u64 {
        self.book.n_login
    }

    /// Runs the reader with OPTS until a stop ends it, and returns then.
    /// INPUTS are more inputs of the loop.  A reader runs once: a second call
    /// returns an error.
    ///
    /// SIGTERM and SIGINT stop the run, as lib_x2cli's do: the process takes
    /// both signals while any run lasts, a signal stops every run, and the last
    /// run to end puts back the handlers the first found.
    /// A stop takes no checkpoint.  It waits for a cut taken before it to go
    /// out, syncs every stream the reader writes, and leaves once every sync
    /// ended.  A method that calls [`CkptCx::fail`] ends the run with its
    /// error, and the reader takes no further checkpoint.  The run asks for no
    /// pubcredit, because an emit has no way to wait for room.
    pub fn run(&mut self, opts: &Options, mut inputs: Vec<Input<Ckpt<A>>>) -> Result<(), Error> {
        let stop_in = self.stop_in.take().ok_or_else(|| {
            Error::Io(std::io::Error::other(
                "x2.Ckpt: a checkpoint reader runs once",
            ))
        })?;
        if self.book.cut.len() > 100 {
            return Err(Error::App(Box::new(CkptError {
                tag: "ckpt_cut_long".into(),
                text: format!(
                    "ckpt_cut_long  cut:{}  comment:a cut entry name holds at most 100 bytes",
                    self.book.cut
                ),
            })));
        }
        let mut opts = opts.clone();
        opts.pubcredit = false;
        inputs.insert(0, stop_in);
        let stop = self.stopper();
        // the watch drops as the run returns or unwinds (CkptOnTerminate)
        let _watch =
            crate::signal::watch(&[SIGTERM, SIGINT], move || stop.stop()).map_err(Error::Io)?;
        crate::run(&opts, self, inputs)
    }

    /// The stop handle's input (CkptOnTerminate and ckpt_sig_check_Step): ask
    /// for the stop, which waits for a held cut while a session is up.
    fn on_stop(&mut self, c: &mut Client) {
        if !self.book.failed {
            self.book.sig_stop = true;
            self.book.stop_maybe(c);
        }
    }

    /// Runs the step of the sequence that waits for event EV.
    fn step(&mut self, c: &mut Client, ev: Event<'_>) -> Step {
        match ev {
            Event::AuthOk { msg, .. } => {
                self.book.acklevel = msg.acklevel;
                self.book.n_login += 1;
                self.book.connected = true;
                self.begin(c)
            }
            Event::Disconnected { .. } => {
                self.book.connected = false;
                self.book.lost(c)
            }
            Event::Opened(m) => self.opened(c, &m),
            Event::OpenEnd(m) => self.open_end(c, m.request_id),
            Event::GwError(m) => self.error(c, &m),
            Event::Records(r) => self.records(c, &r),
            Event::GwMsg(m) => {
                self.book.gw_msg(c, m.msg);
                Ok(())
            }
            Event::SyncEnd(m) => {
                self.book.syncs.retain(|s| *s != m.stream_id);
                self.book.leave_maybe(c);
                Ok(())
            }
            Event::Rejected(m) => self.book.ack(c, m.reason, m.beg),
            _ => Ok(()),
        }
    }

    // ------------------------------------------------------------------
    // resume and resolve

    /// Starts a resume at the login (CkptBegin): empty the book, have the app
    /// empty its state, and open the cut entry with a trailing slash, which
    /// asks for the streams the cut names and where each stands.
    fn begin(&mut self, c: &mut Client) -> Step {
        if self.book.leaving {
            let _ = c.leave();
            Ok(())
        } else {
            self.book.clear_book();
            self.book.resettable = self.app.reset();
            self.book.phase = Some(Phase::Resume);
            let name = format!("{}/", self.book.cut);
            self.book.resume_rid = Some(self.book.open(c, &name, Openmode::read)?);
            Ok(())
        }
    }

    /// An open answered one stream (CkptOpenResponse).  In the resume phase it
    /// is a cut component.  In the resolve and write phases it answers the open
    /// that is out.
    fn opened(&mut self, c: &mut Client, e: &UAOpenedMsg<'_>) -> Step {
        let b = &mut self.book;
        match b.pending {
            _ if b.phase == Some(Phase::Resume) && Some(e.request_id) == b.resume_rid => {
                b.comps.push((e.stream_id, e.beg_seq, e.part_beg_seq));
                Ok(())
            }
            Some((which, rid)) if rid == e.request_id => self.open_response(c, which, e),
            _ => Ok(()),
        }
    }

    /// An open ended (CkptEndRequest).  The end of the resume open says the
    /// whole cut has arrived.  A cold start's refused resume open ends after
    /// the resolve has begun, which the phase test lets pass.  The end of the
    /// pending open before any answer means its name selects no stream.
    fn open_end(&mut self, c: &mut Client, rid: RequestId) -> Step {
        let b = &mut self.book;
        match b.pending {
            _ if b.phase == Some(Phase::Resume) && Some(rid) == b.resume_rid => {
                self.begin_resolve(c)
            }
            Some((which, pending)) if pending == rid => {
                let name = b.decl(which).name.clone();
                b.refuse(
                    c,
                    "ckpt_error",
                    &[
                        ("stream", name),
                        ("text", "the open answered no stream".into()),
                    ],
                )
            }
            _ => Ok(()),
        }
    }

    /// The open of the pending declaration WHICH answered E
    /// (CkptOpenResponse).  A read open pairs the stream with the cut's
    /// component by id, which gives an input its resume position.  An output's
    /// append open seeds its cursor from the restored snapshot.  The state
    /// stream's seeds it from the snapshot the resume restored, or from the
    /// stream's end when the snapshot came from another stream, and starts the
    /// eof watch that settles the cuts.
    fn open_response(&mut self, c: &mut Client, which: Which, e: &UAOpenedMsg<'_>) -> Step {
        let b = &mut self.book;
        b.pending = None;
        let resolve = b.phase == Some(Phase::Resolve);
        let comp = if resolve {
            b.find_comp(e.stream_id)
        } else {
            None
        };
        let foreign_snap = b.snap_from.is_some();
        let snapout = b.snapouts.iter().find(|x| x.0 == e.stream_id).map(|x| x.1);
        let acklevel = b.acklevel;
        let s = b.decl_mut(which);
        s.sid = Some(e.stream_id);
        s.part_resume = comp.map_or(e.part_beg_seq, |x| x.2);
        if resolve {
            s.resume = comp.map_or(0, |x| x.1);
            s.incut = comp.is_some();
            self.resolve_next(c)
        } else {
            s.wopen = true;
            if which == Which::State {
                s.next = if !s.incut && foreign_snap {
                    e.eof
                } else {
                    s.resume
                };
                let rid = c.request_id();
                let mut frame = Vec::new();
                UGWatchMsg {
                    request_id: rid,
                    verb: Watchverb::add,
                    watchtype: Watchtype::eof,
                    acklevel,
                    path: s.name.as_bytes(),
                }
                .encode_into(&mut frame);
                b.watch_rid = Some(rid);
                b.send(c, &frame)?;
            } else {
                s.resume = snapout.unwrap_or(s.resume);
                s.next = s.resume;
            }
            self.open_next(c)
        }
    }

    /// Enters the resolve phase (CkptBeginResolve).
    fn begin_resolve(&mut self, c: &mut Client) -> Step {
        self.book.phase = Some(Phase::Resolve);
        self.resolve_next(c)
    }

    /// Opens the next input, then the state stream, for read
    /// (CkptResolveNext), or leaves the resolve phase when each holds an id.
    fn resolve_next(&mut self, c: &mut Client) -> Step {
        let b = &mut self.book;
        let nxt = b
            .ins
            .iter()
            .position(|s| s.sid.is_none())
            .map(Which::In)
            .or((b.state.sid.is_none()).then_some(Which::State));
        match nxt {
            Some(which) => b.stream_open(c, which, Openmode::read),
            None => self.end_resolve(c),
        }
    }

    /// Leaves the resolve phase (CkptEndResolve): fetch the snapshot from the
    /// state stream when the cut names it, or from the one stream the cut
    /// names that no declaration stands on, which is a twin's state stream.  A
    /// cut that names several such streams and not the reader's is refused,
    /// and so is a reader whose inputs ride several partitions.
    fn end_resolve(&mut self, c: &mut Client) -> Step {
        let b = &mut self.book;
        let others: Vec<(StreamId, u64, u64)> = b
            .comps
            .iter()
            .copied()
            .filter(|x| b.find_id(x.0).is_none())
            .collect();
        let own = b.state.incut;
        let from_other = !own && others.len() == 1;
        let none = !own && others.len() > 1;
        if !from_other {
            for comp in &others {
                let attrs = [
                    ("stream_id", comp.0.value.to_string()),
                    ("seq", comp.1.to_string()),
                ];
                self.app.log("ckpt_skip", &attrs);
            }
        }
        if !b.one_part() {
            let cut = b.cut.clone();
            b.refuse(
                c,
                "ckpt_input_part",
                &[
                    ("cut", cut),
                    (
                        "comment",
                        "every input of a checkpointing reader rides one partition; \
                         create the inputs with -parent naming one partition"
                            .into(),
                    ),
                ],
            )
        } else if own {
            let (sid, seq) = (b.state.id(), b.state.resume);
            b.begin_snap(c, sid, seq)
        } else if from_other {
            let attrs = [
                ("stream_id", others[0].0.value.to_string()),
                ("seq", others[0].1.to_string()),
                ("state", b.state.name.clone()),
            ];
            self.app.log("ckpt_state_other", &attrs);
            b.begin_snap(c, others[0].0, others[0].1)
        } else if none {
            let attrs = [
                ("cut", b.cut.clone()),
                ("state", b.state.name.clone()),
                ("n_undeclared", others.len().to_string()),
                (
                    "comment",
                    "the cut names several streams this client does not declare, \
                     and not its state stream"
                        .into(),
                ),
            ];
            b.refuse(c, "ckpt_no_state", &attrs)
        } else {
            self.open_for_write(c)
        }
    }

    // ------------------------------------------------------------------
    // snap and write

    /// A record of the snapshot (CkptRecord in the snap phase).  The library's
    /// records give the output cursors and the input positions of the take,
    /// and each record between them goes to the app's state method.  The
    /// terminator ends the fetch and begins the write phase, and what follows
    /// it in the record is the next take, which the restore leaves alone.
    fn snap_records(&mut self, c: &mut Client, r: &UARecordsMsg<'_>, from: StreamId) -> Step {
        let own = Some(from) == self.book.state.sid;
        for rec in messages(r, from) {
            let typ = msg_type(rec.payload);
            if self.book.phase != Some(Phase::Snap) {
                // the next take follows the terminator
            } else if typ == SnapBegMsg::TYPE {
                if let (Some(first), Ok(m)) =
                    (self.book.outs.first_mut(), SnapBegMsg::decode(rec.payload))
                {
                    first.resume = m.out_seq.value;
                }
            } else if typ == SnapOutMsg::TYPE {
                if let Ok(m) = SnapOutMsg::decode(rec.payload) {
                    self.book.snapouts.retain(|x| x.0 != m.stream_id);
                    self.book.snapouts.push((m.stream_id, m.seq.value));
                }
            } else if typ == SnapInMsg::TYPE {
                if let Ok(m) = SnapInMsg::decode(rec.payload) {
                    self.book.snap_in_check(c, &m)?;
                }
            } else if typ == SnapEndMsg::TYPE {
                // the map sits one past the terminator, so the cursor starts two past it
                if own {
                    self.book.state.resume = rec.seq + 2;
                }
                if let Some(rid) = self.book.snap_rid {
                    let _ = c.fetch_abort(rid, b"snapshot read");
                }
                self.open_for_write(c)?;
            } else {
                self.app.state(&rec);
            }
        }
        Ok(())
    }

    /// Enters the write phase (CkptOpenForWrite).
    fn open_for_write(&mut self, c: &mut Client) -> Step {
        self.book.phase = Some(Phase::Write);
        self.open_next(c)
    }

    /// Opens the next output, then the state stream, for append
    /// (CkptOpenNext), or begins the fold when each is open.  Two declarations
    /// on one stream stop the reader here, the first moment every declaration
    /// holds an id.
    fn open_next(&mut self, c: &mut Client) -> Step {
        let b = &mut self.book;
        let nxt = b
            .outs
            .iter()
            .position(|s| !s.wopen)
            .map(Which::Out)
            .or((!b.state.wopen).then_some(Which::State));
        let dup = b.all().into_iter().find(|w| {
            let first = b.decl(*w).sid.and_then(|sid| b.find_id(sid));
            first.is_some_and(|f| f != *w)
        });
        if let Some(which) = nxt {
            b.stream_open(c, which, Openmode::append)
        } else if let Some(w) = dup {
            let s = b.decl(w);
            let same = b
                .find_id(s.id())
                .map_or(String::new(), |f| b.decl(f).name.clone());
            let attrs = [
                ("stream", s.name.clone()),
                ("same_as", same),
                ("stream_id", s.id().value.to_string()),
            ];
            b.refuse(c, "ckpt_dup_stream", &attrs)
        } else {
            self.begin_fold(c)
        }
    }

    // ------------------------------------------------------------------
    // fold

    /// Begins the fold (CkptBeginFold): fetch each input from its resume
    /// position to the live tail.
    fn begin_fold(&mut self, c: &mut Client) -> Step {
        self.book.phase = Some(Phase::Fold);
        let flags = self.book.fetch_flags();
        for i in 0..self.book.ins.len() {
            let s = &self.book.ins[i];
            let (sid, resume) = (s.id(), s.resume);
            self.app.log(
                "ckpt_resume",
                &[("stream", s.name.clone()), ("seq", resume.to_string())],
            );
            let rid = c.request_id();
            self.book.ins[i].fetch = Some(rid);
            self.book.fetch(c, rid, sid, resume, flags)?;
        }
        self.book.stop_maybe(c);
        Ok(())
    }

    /// A fetched record (CkptRecord): the snapshot in the snap phase, and
    /// input in the fold.  A state record that arrives after the snapshot
    /// ended is dropped and counted.
    fn records(&mut self, c: &mut Client, r: &UARecordsMsg<'_>) -> Step {
        let b = &mut self.book;
        let inp = b.ins.iter().position(|s| s.fetch == Some(r.request_id));
        match (b.snap_from, inp) {
            (Some(from), _) if b.snap_rid == Some(r.request_id) && b.phase == Some(Phase::Snap) => {
                self.snap_records(c, r, from)
            }
            _ if b.snap_rid == Some(r.request_id) => {
                b.n_state_drop += 1;
                Ok(())
            }
            (_, Some(i)) if b.phase == Some(Phase::Fold) => self.fold_record(c, r, i),
            _ => Ok(()),
        }
    }

    /// A record R of input I.  Each output's frontier moves past the record on
    /// the output's partition (CkptAdvanceFrontier).  Each message then moves
    /// the input's resume past it and goes to the app's input method; an
    /// x2.SnapReqMsg takes a checkpoint at its position instead (CkptNow).
    fn fold_record(&mut self, c: &mut Client, r: &UARecordsMsg<'_>, i: usize) -> Step {
        if let Ok(txn) = Txnmsg::decode(r.txnmsg) {
            let span = u64::from(txn.nmsg.max(1));
            for o in self.book.outs.iter_mut() {
                let pos = axis_seq(&txn, log_of(o.id()));
                if pos != SEQ_NONE {
                    o.frontier = o.frontier.max((u64::from(txn.epoch), pos + span));
                }
            }
        }
        let sid = self.book.ins[i].id();
        for rec in messages(r, sid) {
            if !self.book.failed && !self.book.leaving {
                let inp = &mut self.book.ins[i];
                if rec.part_seq != SEQ_NONE {
                    inp.part_resume = rec.part_seq + 1;
                }
                inp.resume = rec.seq + 1;
                self.book.in_input = true;
                let mut cx = CkptCx {
                    book: &mut self.book,
                    c,
                };
                if msg_type(rec.payload) == SnapReqMsg::TYPE {
                    cx.checkpoint(&mut self.app);
                } else {
                    cx.book.cur = Some(i);
                    self.app.input(&mut cx, &rec);
                }
                self.book.in_input = false;
            }
        }
        self.book.stop_maybe(c);
        Ok(())
    }

    // ------------------------------------------------------------------
    // answers

    /// A gateway error (CkptError).  Reason No_checkpoint on the resume open is
    /// a cold start: the entry holds no cut, so every input reads from its
    /// beginning.  A refused cut is logged and counted, since it only leaves
    /// the replay of a restart longer.  Every other error ends the run.
    fn error(&mut self, c: &mut Client, e: &UAGwErrorMsg<'_>) -> Step {
        let b = &mut self.book;
        let text = String::from_utf8_lossy(e.text).into_owned();
        let cut_req = b.cut_req.iter().position(|r| *r == e.request_id);
        if b.phase == Some(Phase::Resume)
            && Some(e.request_id) == b.resume_rid
            && e.reason == Reason::No_checkpoint
        {
            self.app.log("ckpt_cold_start", &[("cut", b.cut.clone())]);
            self.begin_resolve(c)
        } else if e.reason == Reason::Stream_held {
            let comment = if b.pending.is_some_and(|(w, _)| w == Which::State) {
                "another process writes this state stream; give each process one of its own"
            } else {
                "another process holds this stream"
            };
            let name = b
                .pending
                .map_or(String::new(), |(w, _)| b.decl(w).name.clone());
            b.refuse(
                c,
                "ckpt_stream_held",
                &[("stream", name), ("comment", comment.into())],
            )
        } else if metric_id_q(e.request_id) {
            // a refusal of a client metric's definition, live or retired, is no part of the
            // checkpoint: it ends nothing
            Ok(())
        } else if let Some(k) = cut_req {
            b.cut_req.remove(k);
            b.n_refused += 1;
            let attrs = [
                ("cut", b.cut.clone()),
                ("reason", e.reason.print()),
                ("text", text),
            ];
            self.app.log("ckpt_refused", &attrs);
            b.leave_maybe(c);
            Ok(())
        } else {
            b.refuse(
                c,
                "ckpt_error",
                &[("reason", e.reason.print()), ("text", text)],
            )
        }
    }
}

impl<A: CkptApp + 'static> Handler for Ckpt<A> {
    /// Routes event EV to the step of the sequence that waits for it.  A
    /// failed reader takes no further step.
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        if !self.book.failed {
            let _ = self.step(c, ev);
        }
    }
}

impl Book {
    /// Empties what a session taught (CkptClearBook): the components, the
    /// positions and ids, the fetches, opens and seals in flight, and each
    /// output's frontier.
    fn clear_book(&mut self) {
        self.phase = None;
        self.comps.clear();
        self.snapouts.clear();
        self.cut_req.clear();
        self.opens.clear();
        self.pending = None;
        self.resume_rid = None;
        self.snap_rid = None;
        self.snap_from = None;
        self.snap_beg = 0;
        self.settle_level = 0;
        self.seal_wait = None;
        self.seal_next = None;
        self.watch_rid = None;
        self.syncs.clear();
        self.in_input = false;
        self.in_snap = false;
        self.cur = None;
        self.state.clear();
        for s in self.ins.iter_mut().chain(self.outs.iter_mut()) {
            s.clear();
        }
    }

    /// Returns every declaration: the state stream, the inputs, the outputs.
    fn all(&self) -> Vec<Which> {
        std::iter::once(Which::State)
            .chain((0..self.ins.len()).map(Which::In))
            .chain((0..self.outs.len()).map(Which::Out))
            .collect()
    }

    fn decl(&self, w: Which) -> &Stream {
        match w {
            Which::State => &self.state,
            Which::In(i) => &self.ins[i],
            Which::Out(i) => &self.outs[i],
        }
    }

    fn decl_mut(&mut self, w: Which) -> &mut Stream {
        match w {
            Which::State => &mut self.state,
            Which::In(i) => &mut self.ins[i],
            Which::Out(i) => &mut self.outs[i],
        }
    }

    /// Returns the first declaration standing on SID, or None (CkptFindId).
    fn find_id(&self, sid: StreamId) -> Option<Which> {
        self.all()
            .into_iter()
            .find(|w| self.decl(*w).sid == Some(sid))
    }

    /// Returns the cut's component standing on SID, or None (CkptFindComp).
    fn find_comp(&self, sid: StreamId) -> Option<(StreamId, u64, u64)> {
        self.comps.iter().copied().find(|x| x.0 == sid)
    }

    /// Returns true when every input rides one partition (CkptOnePartQ).
    fn one_part(&self) -> bool {
        let first = self.ins.first().map(|s| log_of(s.id()));
        self.ins.iter().all(|s| Some(log_of(s.id())) == first)
    }

    /// Returns the flags of every fetch: the acklevel the cluster promises
    /// (CkptAcklevel).
    fn fetch_flags(&self) -> FetchFlags {
        let mut ret = FetchFlags::default();
        ret.set_acklevel(self.acklevel);
        ret
    }

    /// Opens NAME in MODE under a new request id, and returns the id.
    fn open(&mut self, c: &mut Client, name: &str, mode: Openmode) -> Result<RequestId, Halt> {
        let rid = c.request_id();
        match c.open(rid, name, mode, 0) {
            Ok(()) => {
                self.opens.push(rid);
                Ok(rid)
            }
            Err(r) => {
                self.refuse(
                    c,
                    "ckpt_error",
                    &[("stream", name.into()), ("refusal", refusal_text(&r))],
                )?;
                Ok(rid)
            }
        }
    }

    /// Opens declaration WHICH in MODE, and records that its answer is the one
    /// owed (CkptSendStreamOpen).  One open is out at a time.
    fn stream_open(&mut self, c: &mut Client, which: Which, mode: Openmode) -> Step {
        let name = self.decl(which).name.clone();
        let rid = self.open(c, &name, mode)?;
        self.pending = Some((which, rid));
        Ok(())
    }

    /// Reads SID from SEQ to the live tail with FLAGS under RID (CkptSendFetch).
    fn fetch(
        &mut self,
        c: &mut Client,
        rid: RequestId,
        sid: StreamId,
        seq: u64,
        flags: FetchFlags,
    ) -> Step {
        match c.fetch(rid, sid, seq, TAIL, flags) {
            Ok(()) => Ok(()),
            Err(r) => self.refuse(
                c,
                "ckpt_error",
                &[
                    ("stream_id", sid.value.to_string()),
                    ("refusal", refusal_text(&r)),
                ],
            ),
        }
    }

    /// Sends the frame MSG to the gateway (CkptSend).
    fn send(&mut self, c: &mut Client, msg: &[u8]) -> Step {
        match c.send(msg) {
            Ok(()) => Ok(()),
            Err(r) => self.refuse(c, "ckpt_error", &[("refusal", refusal_text(&r))]),
        }
    }

    /// Enters the snap phase, and fetches the snapshot from SID at SEQ with no
    /// end (CkptBeginSnap).  The run's x2.SnapEndMsg ends the fetch.
    fn begin_snap(&mut self, c: &mut Client, sid: StreamId, seq: u64) -> Step {
        self.phase = Some(Phase::Snap);
        self.snap_from = Some(sid);
        let rid = c.request_id();
        self.snap_rid = Some(rid);
        let flags = self.fetch_flags();
        self.fetch(c, rid, sid, seq, flags)
    }

    /// Refuses a snapshot taken at input positions other than the ones the cut
    /// resumes from (CkptSnapInCheck): another writer's records hold the
    /// positions of this reader's snapshot.
    fn snap_in_check(&mut self, c: &mut Client, m: &SnapInMsg) -> Step {
        match self.find_id(m.stream_id) {
            Some(Which::In(i)) if self.ins[i].incut && self.ins[i].resume != m.seq.value => {
                let s = &self.ins[i];
                let attrs = [
                    ("stream", s.name.clone()),
                    ("cut_seq", s.resume.to_string()),
                    ("snap_seq", m.seq.value.to_string()),
                    (
                        "comment",
                        "the cut names a snapshot taken at other input positions, which \
                         another writer's records hold; reset the state stream with the cut entry"
                            .into(),
                    ),
                ];
                self.refuse(c, "ckpt_snap_foreign", &attrs)
            }
            _ => Ok(()),
        }
    }

    /// The connection went (CkptLost).  A reader that is leaving, or asked to
    /// stop, leaves at once, since a held cut goes out only on a session.  One
    /// that logged in and cannot empty its state ends the run.  Any other lets
    /// go of its opens and fetches, so the x2cli library reopens none of them,
    /// and resumes from the cut at the next login: one that never logged in
    /// holds no state to empty.  The cuts and syncs sent on the session get no
    /// answer, so the reader stops waiting for them.
    fn lost(&mut self, c: &mut Client) -> Step {
        self.cut_req.clear();
        self.syncs.clear();
        if self.leaving || self.sig_stop {
            self.leaving = true;
            let _ = c.leave();
            Ok(())
        } else if !self.resettable && self.n_login > 0 {
            let phase = self
                .phase
                .map_or(String::new(), |p| format!("{p:?}").to_lowercase());
            let attrs = [
                ("phase", phase),
                (
                    "comment",
                    "the app gives no reset, so it cannot resume in place; \
                     restart it to resume from the cut"
                        .into(),
                ),
            ];
            self.refuse(c, "ckpt_no_reset", &attrs)
        } else {
            let snap = if self.phase == Some(Phase::Snap) {
                self.snap_rid
            } else {
                None
            };
            let aborts: Vec<RequestId> = self
                .ins
                .iter()
                .filter_map(|s| s.fetch)
                .chain(snap)
                .collect();
            for rid in aborts {
                let _ = c.fetch_abort(rid, b"");
            }
            for rid in std::mem::take(&mut self.opens) {
                let _ = c.close_open(rid);
            }
            self.phase = None;
            Ok(())
        }
    }

    /// Publishes the frame MSG on declaration WHICH at its write cursor, and
    /// moves the cursor (PublishSeqmsg at Postincr).
    fn publish(&mut self, c: &mut Client, which: Which, msg: &[u8]) -> Step {
        let s = self.decl(which);
        let (sid, next) = (s.id(), s.next);
        match c.publish(sid, next, msg) {
            Ok(()) => {
                self.decl_mut(which).next += 1;
                Ok(())
            }
            Err(r) => {
                let attrs = [
                    ("stream", s.name.clone()),
                    ("seq", next.to_string()),
                    ("refusal", refusal_text(&r)),
                ];
                self.refuse(c, "ckpt_reject", &attrs)
            }
        }
    }

    /// Publishes the generated message MSG on declaration WHICH, as publish
    /// does.
    fn publish_msg(&mut self, c: &mut Client, which: Which, msg: &impl Encode) -> Step {
        let mut frame = Vec::new();
        msg.encode_into(&mut frame);
        self.publish(c, which, &frame)
    }

    /// A refused publish (CkptAck).  A duplicate seqno is a record that
    /// already landed, and any other refusal ends the run.
    fn ack(&mut self, c: &mut Client, reason: Reason, beg: u64) -> Step {
        if reason == Reason::Success || reason == Reason::Duplicate_seqno {
            Ok(())
        } else {
            self.refuse(
                c,
                "ckpt_reject",
                &[("seq", beg.to_string()), ("reason", reason.print())],
            )
        }
    }

    /// Takes a checkpoint (CkptTake): open the snapshot run with
    /// x2.SnapBegMsg, name each further output's cursor in an x2.SnapOutMsg
    /// and each input's position in an x2.SnapInMsg, build the cut, let the
    /// app's snap method write the state, and close the run (CkptSnapClose).
    fn take(&mut self, c: &mut Client, app: &mut dyn CkptApp) -> Step {
        let b = self;
        b.snap_beg = b.state.next;
        let out_seq = b.outs.first().map_or(0, |o| o.next);
        b.publish_msg(
            c,
            Which::State,
            &SnapBegMsg {
                out_seq: SeqType { value: out_seq },
            },
        )?;
        let outs: Vec<SnapOutMsg> = b.outs[1.min(b.outs.len())..]
            .iter()
            .map(|o| SnapOutMsg {
                stream_id: o.id(),
                seq: SeqType { value: o.next },
            })
            .collect();
        for m in &outs {
            b.publish_msg(c, Which::State, m)?;
        }
        let ins: Vec<SnapInMsg> = b
            .ins
            .iter()
            .map(|s| SnapInMsg {
                stream_id: s.id(),
                seq: SeqType { value: s.resume },
            })
            .collect();
        for m in &ins {
            b.publish_msg(c, Which::State, m)?;
        }
        let comp = b.build_comp();
        b.in_snap = true;
        app.snap(&mut CkptCx { book: b, c });
        b.in_snap = false;
        let beg = b.snap_beg.to_string();
        if b.failed {
            app.log("ckpt_abandon", &[("run_beg", beg)]);
            Err(Halt)
        } else {
            b.snap_close(c, comp)?;
            app.log(
                "ckpt_take",
                &[("run_beg", beg), ("out_seq", out_seq.to_string())],
            );
            Ok(())
        }
    }

    /// Returns the lowest position the checkpoint still needs on the partition
    /// of S (CkptPartFloor).
    fn part_floor(&self, s: &Stream) -> u64 {
        let log = log_of(s.id());
        self.ins
            .iter()
            .filter(|i| log_of(i.id()) == log)
            .map(|i| i.part_resume)
            .fold(s.part_resume, u64::min)
    }

    /// Returns the cut's components as the bytes of x2.Cutcomp rows, sorted by
    /// stream id (CkptBuildComp): each input at its resume position and its
    /// partition's floor, and the state stream at the snapshot just begun, with
    /// the partition axis left for the committer.
    fn build_comp(&self) -> Vec<u8> {
        let mut rows: Vec<Cutcomp> = self
            .ins
            .iter()
            .map(|s| Cutcomp {
                stream_id: s.id(),
                seq: SeqType { value: s.resume },
                part_seq: SeqType {
                    value: self.part_floor(s),
                },
            })
            .collect();
        rows.push(Cutcomp {
            stream_id: self.state.id(),
            seq: SeqType {
                value: self.snap_beg,
            },
            part_seq: SeqType { value: SEQ_NONE },
        });
        rows.sort_by_key(|x| x.stream_id.value);
        let mut ret = Vec::new();
        for row in &rows {
            row.encode_into(&mut ret);
        }
        ret
    }

    /// Closes the snapshot run (CkptSnapClose): publish x2.SnapEndMsg and the
    /// map right behind it, and hold the cut COMP until the snapshot settles
    /// (CkptSealHold).
    fn snap_close(&mut self, c: &mut Client, comp: Vec<u8>) -> Step {
        self.publish_msg(c, Which::State, &SnapEndMsg {})?;
        let state_end = self.state.next;
        let raw = raw_record(&comp);
        let map = KeyedMsg {
            expires: Default::default(),
            flags: Default::default(),
            key: MAP_KEY,
            payload: &raw,
        };
        self.publish_msg(c, Which::State, &map)?;
        if self.seal_wait.is_none() {
            self.seal_wait = Some((comp, state_end));
        } else {
            self.seal_next = Some((comp, state_end));
        }
        self.seal_settle(c);
        Ok(())
    }

    /// Sends the newest held cut whose snapshot the eof watch reported settled,
    /// and drops the held cuts it supersedes (CkptSealSettle).  The oldest
    /// waits in seal_wait and each later one replaces seal_next, so a reader
    /// that takes faster than the cluster settles still gets a cut through once
    /// per settlement.
    fn seal_settle(&mut self, c: &mut Client) {
        let level = self.settle_level;
        let nxt = self.seal_next.as_ref().is_some_and(|s| s.1 <= level);
        let wait = !nxt && self.seal_wait.as_ref().is_some_and(|s| s.1 <= level);
        let seal = if nxt {
            self.seal_wait = None;
            self.seal_next.take()
        } else if wait {
            let ret = self.seal_wait.take();
            self.seal_wait = self.seal_next.take();
            ret
        } else {
            None
        };
        if let Some(seal) = seal {
            self.send_cut(c, &seal.0);
        }
    }

    /// Points the cut entry at the cut COMP, with x2.UGCutMsg (CkptSendCut).
    fn send_cut(&mut self, c: &mut Client, comp: &[u8]) {
        let rid = c.request_id();
        self.cut_req.push(rid);
        let mut frame = Vec::new();
        UGCutMsg {
            request_id: rid,
            entry: Smallstr100 {
                ch: x2gen::Rpascal::new(self.cut.as_bytes()),
            },
            owner: Default::default(),
            comp,
        }
        .encode_into(&mut frame);
        let _ = self.send(c, &frame);
    }

    /// A gateway message the x2cli library passes through, the frame MSG: an
    /// eof report on the state stream's watch raises the settled level
    /// (CkptEof), and the end of a cut request says the cut landed
    /// (CkptEndRequest).
    fn gw_msg(&mut self, c: &mut Client, msg: &[u8]) {
        let typ = msg_type(msg);
        if typ == GUEofMsg::TYPE {
            if let Ok(m) = GUEofMsg::decode(msg)
                && Some(m.request_id) == self.watch_rid
            {
                self.settle_level = self.settle_level.max(m.eof_level.value);
                self.seal_settle(c);
                self.stop_maybe(c);
            }
        } else if typ == GUEndRequestMsg::TYPE
            && let Ok(m) = GUEndRequestMsg::decode(msg)
        {
            self.cut_req.retain(|r| *r != m.request_id);
            self.leave_maybe(c);
        }
    }

    /// Begins leaving once a stop was asked for and no cut is held on a live
    /// session: sync every stream the reader writes.  A reader with no
    /// connection leaves at once.
    fn stop_maybe(&mut self, c: &mut Client) {
        if self.sig_stop && !self.leaving && (self.seal_wait.is_none() || !self.connected) {
            self.leaving = true;
            if self.phase.is_some() {
                let writers: Vec<StreamId> = self
                    .outs
                    .iter()
                    .chain(std::iter::once(&self.state))
                    .filter(|s| s.wopen)
                    .map(|s| s.id())
                    .collect();
                for sid in writers {
                    if c.sync(sid).is_ok() {
                        self.syncs.push(sid);
                    }
                }
            }
            self.leave_maybe(c);
        }
    }

    /// Leaves once the stop's syncs ended and every cut sent was answered.
    fn leave_maybe(&mut self, c: &mut Client) {
        if self.leaving && self.syncs.is_empty() && self.cut_req.is_empty() {
            let _ = c.leave();
        }
    }

    /// Ends the run over a checkpoint the reader must not take or restore
    /// (CkptRefuse): fail the sequence and end the run with [`CkptError`]
    /// naming TAG and ATTRS.
    fn refuse(&mut self, c: &mut Client, tag: &str, attrs: &[(&str, String)]) -> Step {
        self.failed = true;
        let mut text = tag.to_string();
        for (k, v) in attrs {
            text.push_str(&format!("  {k}:{v}"));
        }
        c.fail(CkptError {
            tag: tag.to_string(),
            text,
        });
        Err(Halt)
    }
}

impl CkptCx<'_> {
    /// Returns the name of the input whose record the input method holds.
    pub fn stream(&self) -> &str {
        self.book.cur.map_or("", |i| &self.book.ins[i].name)
    }

    /// Appends MSG, one whole frame, to output OUT, an index into the outputs,
    /// at the next position the reader has reached there (CkptEmit).  A call
    /// outside the input method, or with an OUT past the outputs, ends the run
    /// with [`CkptError`], since the input determines where each output record
    /// goes.  A source stamp goes ahead of the record when the frontier on the
    /// output's partition moved.
    pub fn emit(&mut self, out: usize, msg: &[u8]) {
        let b = &mut *self.book;
        if b.failed {
            // a failed reader writes nothing
        } else if !b.in_input {
            let comment =
                "an output record goes at a position the input determines: call emit from input";
            let _ = b.refuse(
                self.c,
                "ckpt_emit_outside_input",
                &[("comment", comment.into())],
            );
        } else if out >= b.outs.len() {
            let attrs = [
                ("out", out.to_string()),
                ("n_output", b.outs.len().to_string()),
            ];
            let _ = b.refuse(self.c, "ckpt_no_output", &attrs);
        } else if b.phase == Some(Phase::Fold) {
            let o = &mut b.outs[out];
            let stamp = (o.frontier != o.stamp_sent).then(|| {
                o.stamp_sent = o.frontier;
                let mut frame = Vec::new();
                UGStampMsg {
                    part_id: log_of(o.id()),
                    source_stamp: EpochEof {
                        epoch: o.frontier.0,
                        eof: o.frontier.1,
                    },
                }
                .encode_into(&mut frame);
                frame
            });
            let sent = stamp.map_or(Ok(()), |frame| b.send(self.c, &frame));
            if sent.is_ok() {
                let _ = b.publish(self.c, Which::Out(out), msg);
            }
        }
    }

    /// Appends MSG, one whole frame, to the snapshot being written
    /// (CkptPublishSnap).  Call it from the snap method, once per state record;
    /// a call outside it ends the run with [`CkptError`].
    pub fn publish_snap(&mut self, msg: &[u8]) {
        let b = &mut *self.book;
        if b.failed {
            // a failed reader writes nothing
        } else if !b.in_snap {
            let comment = "a state record belongs to a snapshot: call publish_snap from snap";
            let _ = b.refuse(
                self.c,
                "ckpt_snap_outside_snap",
                &[("comment", comment.into())],
            );
        } else if b.phase == Some(Phase::Fold) {
            let _ = b.publish(self.c, Which::State, msg);
        }
    }

    /// Takes a checkpoint at the position of the input the input method holds
    /// (CkptNow): the reader calls APP's snap method at once, so the snapshot
    /// holds the app's state at the call.  APP is the app whose input method
    /// calls it: pass `self`.  A call outside the input method ends the run
    /// with [`CkptError`], since a snapshot at a moment the input does not
    /// determine lands where a replay writes other records.  A failed or a
    /// stopping reader takes none, and so does a call from the snap method.
    pub fn checkpoint(&mut self, app: &mut dyn CkptApp) {
        let b = &mut *self.book;
        if b.failed || b.in_snap {
            // a failed reader takes no checkpoint, and a snapshot is one run
        } else if !b.in_input {
            let comment = "a snapshot is taken at an input position: call checkpoint from input";
            let _ = b.refuse(
                self.c,
                "ckpt_take_outside_input",
                &[("comment", comment.into())],
            );
        } else if b.phase == Some(Phase::Fold) && !b.leaving {
            let _ = b.take(self.c, app);
        }
    }

    /// Asks the run to stop once the method returns, as [`CkptStop::stop`]
    /// does.
    pub fn stop(&mut self) {
        self.book.sig_stop = !self.book.failed;
    }

    /// Ends the run with the error ERR (CkptFail): the reader takes no further
    /// checkpoint, and [`Ckpt::run`] returns ERR.
    pub fn fail(&mut self, err: impl Into<Box<dyn StdError + Send + Sync>>) {
        self.book.failed = true;
        self.c.fail(err);
    }

    /// Returns the client, for requests outside the checkpoint: a query, a
    /// metric.
    pub fn client(&mut self) -> &mut Client {
        self.c
    }
}

/// The handle that asks a checkpoint reader's run to stop, from any thread.
#[derive(Clone)]
pub struct CkptStop {
    feed: Feed<()>,
}

impl CkptStop {
    /// Asks the run to stop, as lib_x2cli's SIGTERM does.  It never blocks.
    pub fn stop(&self) {
        let _ = self.feed.send(());
    }
}

/// Returns the type of the frame MSG, or 0 when it is shorter than a header.
fn msg_type(msg: &[u8]) -> u32 {
    msg.get(..4)
        .and_then(|b| b.try_into().ok())
        .map_or(0, u32::from_le_bytes)
}

/// Returns the refusal R as lib_x2cli prints it: why, by name, and its seq.
fn refusal_text(r: &crate::Refusal) -> String {
    format!("{}@{}", crate::Refusal::why_print(r.why), r.seq)
}
