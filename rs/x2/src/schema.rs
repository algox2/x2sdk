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
// Source: rs/x2/src/schema.rs
//

//! The schema loader of an app that reads fields of app messages, as
//! lib_x2cli's schema.cpp loads them, and the field reader, as its field.cpp
//! reads one.
//!
//! A record of an app message carries the cluster's type number of its layout.
//! /sys/schema keeps the x2db.appmsg row of each number under appmsg/<type>,
//! and the row names the layout's id, under which /sys/schema keeps the
//! layout's text.  A reader that meets a number it has not met asks /sys/schema
//! for the row, then for the layout, with one key query each, and holds back
//! the records that need them until both settle.  A number whose row was not
//! found is asked again by a record that arrived after it settled, a second or
//! more after it settled, since the key query may have reached a committer that
//! did not hold the row yet.
//!
//! The loader runs in the loop beside the app, as Admin does; the contract of
//! the x2cli library leaves schemas out (txt/x2/x2cli.md, Out of scope).  The
//! app hands it every event, and acts on the events it returns: the event
//! itself, none while the event waits behind a record that needs a schema, or
//! the events a settled schema releases, in the order they came.  A returned
//! event is a [`Held`], an owned copy, since an event borrows from the loop's
//! buffer for one handler call.
//!
//! A field read looks through the X2 wrappers around the payload: @key of a
//! keyed message, @<name> of a header.  An app's openacr message reads by its
//! layout.  A JSON or Avro body is not decoded here yet, and reads as
//! unparsed.

use std::collections::{HashMap, VecDeque};
use std::time::{Duration, Instant};

use lib_x2prot::{Msg, Msgfield};
use x2gen::Encode;
use x2gen::algo::Fldtype;
use x2gen::lib_x2cli::{Absent, Fieldkind, Fieldval};
use x2gen::x2::{
    EventTimeMsg, GUEndRequestMsg, GUQueryRecMsg, HeadersMsg, Key, KeyedMsg, Openmode, RawMsg,
    RequestId, SchemaMsg, SsimMsg, StreamId, TextMsg, Txnmsg, UGQueryKeyMsg,
};

use crate::client::{Client, Event};

/// An event as the loader hands it on: the UA frame it came as, and the
/// loop's transport facts, owned, so a held record outlives the handler call
/// it arrived in.
#[derive(Debug, Clone)]
pub struct Held {
    frame: Vec<u8>,
    addr: String,
    error: String,
}

impl Held {
    /// Returns a copy of EV.
    pub(crate) fn of(ev: &Event<'_>) -> Held {
        let mut frame = Vec::new();
        let (mut addr, mut error) = ("", "");
        match ev {
            Event::AuthOk { msg, addr: a } => {
                msg.encode_into(&mut frame);
                addr = a;
            }
            Event::Opened(m) => _ = m.encode_into(&mut frame),
            Event::OpenEnd(m) => _ = m.encode_into(&mut frame),
            Event::Records(m) => _ = m.encode_into(&mut frame),
            Event::Gap(m) => _ = m.encode_into(&mut frame),
            Event::FetchEnd(m) => _ = m.encode_into(&mut frame),
            Event::SyncEnd(m) => _ = m.encode_into(&mut frame),
            Event::WriteEnd(m) => _ = m.encode_into(&mut frame),
            Event::Closed(m) => _ = m.encode_into(&mut frame),
            Event::Acked(m) => _ = m.encode_into(&mut frame),
            Event::Rejected(m) => _ = m.encode_into(&mut frame),
            Event::PubRoom(m) => _ = m.encode_into(&mut frame),
            Event::Appmsg(m) => _ = m.encode_into(&mut frame),
            Event::GwError(m) => _ = m.encode_into(&mut frame),
            Event::GwMsg(m) => _ = m.encode_into(&mut frame),
            Event::Disconnected {
                msg,
                addr: a,
                error: e,
            } => {
                msg.encode_into(&mut frame);
                (addr, error) = (a, e);
            }
            Event::Unreachable { msg, error: e } => {
                msg.encode_into(&mut frame);
                error = e;
            }
            Event::Ended(m) => _ = m.encode_into(&mut frame),
        }
        Held {
            frame,
            addr: addr.to_string(),
            error: error.to_string(),
        }
    }

    /// Returns the event, which borrows from the copy.
    pub fn event(&self) -> Event<'_> {
        Event::decode(&self.frame, &self.addr, &self.error).expect("a held event decodes")
    }
}

/// The states of a schema the loader knows of.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum State {
    /// Waits for /sys/schema to open, to be asked for.
    Ask,
    /// Its key query is out.
    Asked,
    /// /sys/schema holds it.
    Known,
    /// /sys/schema holds none, or the read of it failed.  A schema no
    /// answer settled (Entry::answered clear) is asked again by a record that
    /// arrived after it settled, when it settled a second or more ago.
    Unknown,
}

/// How long a schema stays unknown before a record that arrived after it settled
/// asks again.
const REASK: Duration = Duration::from_secs(1);

/// One schema the loader knows of (lib_x2cli's FSchema): a layout filed by its
/// own id, or the record of a cluster type number APPTYPE, filed by
/// lib_x2prot::get_appmsg_schema_id of the number.
#[derive(Debug, Clone)]
struct Entry {
    apptype: u32,
    state: State,
    ask: Option<RequestId>,
    layout_id: [u8; 16],
    msg: Option<Msg>,
    fields: Vec<Msgfield>,
    /// The parks that wait for it, by their key.
    waiting: Vec<(u32, u64)>,
    /// When it last settled unknown.
    unknown_at: Option<Instant>,
    /// The gateway answered the key query (lib_x2cli's FSchema.answered): an
    /// end with no record, or a record.  A failed or unsent query leaves it
    /// clear.
    answered: bool,
    /// The parked events whose last walk named it (lib_x2cli's zd_pin).
    pins: u32,
    /// settle hands on its parks (lib_x2cli's FSchema.settling).
    settling: bool,
}

impl Entry {
    fn settled(&self) -> bool {
        matches!(self.state, State::Known | State::Unknown)
    }
}

/// The most unknown schemas that no parked event pins, and the most key queries
/// outstanding, unless the app sets another (lib_x2cli's FDb.max_schema_miss).
pub const MAX_SCHEMA_MISS: u32 = 1024;

/// The counters of the loader (lib_x2cli's trace fields of the same names).
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct Trace {
    /// Times a schema to ask for found max_schema_miss key queries out or
    /// queued, so its park waited for room.
    pub n_schema_ask_full: u64,
    /// Unknown schemas forgotten, the oldest first, past max_schema_miss.
    pub n_schema_evict: u64,
}

/// The key of a request id: its proc and its value.
fn rid_key(id: RequestId) -> (u32, u64) {
    (id.proc_id.value, id.value)
}

/// Returns the frames BUF holds back to back, up to the first that does not
/// frame.
fn frames(buf: &[u8]) -> Vec<&[u8]> {
    let mut ret = Vec::new();
    let mut pos = 0;
    while buf.len() - pos >= 8 {
        let n =
            u32::from_le_bytes([buf[pos + 4], buf[pos + 5], buf[pos + 6], buf[pos + 7]]) as usize;
        if n < 8 || n > buf.len() - pos {
            break;
        }
        ret.push(&buf[pos..pos + n]);
        pos += n;
    }
    ret
}

/// Returns the type of the message at the head of BUF, or 0.
fn msg_type(buf: &[u8]) -> u32 {
    if buf.len() < 8 {
        0
    } else {
        u32::from_le_bytes([buf[0], buf[1], buf[2], buf[3]])
    }
}

/// Returns a Fieldval absent for the reason ABSENT.
fn absent(absent: Absent) -> Fieldval {
    Fieldval {
        absent,
        ..Fieldval::default()
    }
}

/// Returns a Fieldval that holds the string TEXT.
fn string(text: &[u8]) -> Fieldval {
    Fieldval {
        kind: Fieldkind::string,
        str: String::from_utf8_lossy(text).into_owned(),
        ..Fieldval::default()
    }
}

/// Returns VAL as the C++ code prints a lib_x2cli.Fieldval row, as x2read
/// -field prints it.
pub fn fieldval_text(val: &Fieldval) -> String {
    format!(
        "lib_x2cli.Fieldval{}{}{}{}{}",
        algo_lib::keyval("kind", &val.kind.print()),
        algo_lib::keyval("absent", &val.absent.print()),
        algo_lib::keyval("i", &val.i.to_string()),
        algo_lib::keyval("d", &algo_lib::double(val.d)),
        algo_lib::keyval("str", &val.str)
    )
}

/// Returns the value of the header named NAME in HDR, a canonical header block
/// of repeated u16 name-len, name, u32 value-len and value, or None.  Names
/// compare without regard to ASCII case, and a repeated name reads as its
/// first.
fn find_header<'a>(hdr: &'a [u8], name: &str) -> Option<&'a [u8]> {
    let mut pos = 0;
    while hdr.len() - pos >= 2 {
        let nl = u16::from_le_bytes([hdr[pos], hdr[pos + 1]]) as usize;
        if hdr.len() - pos < 2 + nl + 4 {
            break;
        }
        let at = pos + 2 + nl;
        let vl = u32::from_le_bytes([hdr[at], hdr[at + 1], hdr[at + 2], hdr[at + 3]]) as usize;
        if hdr.len() - pos < 2 + nl + 4 + vl {
            break;
        }
        if hdr[pos + 2..at].eq_ignore_ascii_case(name.as_bytes()) {
            return Some(&hdr[at + 4..at + 4 + vl]);
        }
        pos = at + 4 + vl;
    }
    None
}

/// An event held on a park (lib_x2cli's FParked).  `pins` is lib_x2cli's
/// zd_pin: the schemas its last walk pinned, oldest first (see
/// [`Schema::miss`]).  `arrived` is lib_x2cli's arrived_at: when the event
/// came, for [`stale_q`].
#[derive(Debug, Clone)]
struct Parked {
    held: Held,
    arrived: Instant,
    pins: Vec<[u8; 16]>,
}

/// Returns whether entry E, unknown, settled so long ago for a record that
/// arrived at SINCE that a walk of the record asks for it again: it settled
/// before SINCE, and a second ago or more (lib_x2cli's StaleQ).  A schema that
/// settled while the record waited is the answer to the record's own query, so
/// each schema is asked again at most once for a record, and its walk ends.
fn stale_q(e: &Entry, since: Instant) -> bool {
    e.state == State::Unknown
        && e.unknown_at
            .is_some_and(|t| t < since && t.elapsed() >= REASK)
}

/// Loads the openacr layouts of the app messages an app reads, from
/// /sys/schema, and reads their fields ([`Schema::field`]).  Hand it every
/// event of the client ([`Schema::handle`]), and act on the events it returns.
/// Its requests take ids from the client's request_id(), as the app's do.
///
/// A writer picks the schema ids its records name, so the loader bounds what
/// such ids grow (lib_x2cli's max_schema_miss): at most
/// [`Schema::max_schema_miss`] key queries are out or queued, and a schema to
/// ask for past that gets no entry; the park of the record that names it waits
/// for room (`room`, lib_x2cli's zd_park_room) until a key query settles.  At
/// most that many unknown schemas that no parked event pins are held
/// (`unknown`, lib_x2cli's zd_schema_unknown), the oldest forgotten first, plus
/// those the parked events name.
#[derive(Debug)]
pub struct Schema {
    open: Option<RequestId>,
    sid: Option<StreamId>,
    refused: bool,
    max_schema_miss: u32,
    entries: HashMap<[u8; 16], Entry>,
    asks: Vec<[u8; 16]>,
    ask_by: HashMap<(u32, u64), [u8; 16]>,
    /// The schemas settled unknown, oldest first (lib_x2cli's
    /// zd_schema_unknown).
    unknown: VecDeque<[u8; 16]>,
    parks: HashMap<(u32, u64), Vec<Parked>>,
    /// The parks that wait for room, oldest first (lib_x2cli's zd_park_room).
    room: VecDeque<(u32, u64)>,
    trace: Trace,
    out: Vec<Held>,
}

impl Default for Schema {
    fn default() -> Schema {
        Schema {
            open: None,
            sid: None,
            refused: false,
            max_schema_miss: MAX_SCHEMA_MISS,
            entries: HashMap::new(),
            asks: Vec::new(),
            ask_by: HashMap::new(),
            unknown: VecDeque::new(),
            parks: HashMap::new(),
            room: VecDeque::new(),
            trace: Trace::default(),
            out: Vec::new(),
        }
    }
}

impl Schema {
    /// Returns a loader that knows no schema yet.
    pub fn new() -> Schema {
        Schema::default()
    }

    /// Sets the most unknown schemas that no parked event pins, plus those the
    /// parked events name, and the most key queries out or queued, to MAX
    /// (lib_x2cli's max_schema_miss; default 1024).  At 0 no new key query is
    /// sent: a new schema settles unknown at once, and one unknown schema is
    /// kept.
    pub fn set_max_schema_miss(&mut self, max: u32) {
        self.max_schema_miss = max;
    }

    /// Returns the most unknown schemas that no parked event pins, and the most
    /// key queries out or queued.
    pub fn max_schema_miss(&self) -> u32 {
        self.max_schema_miss
    }

    /// Returns the counters.
    pub fn trace(&self) -> Trace {
        self.trace
    }

    /// Returns the number of key queries out or queued.
    fn n_asked(&self) -> usize {
        self.asks.len() + self.ask_by.len()
    }

    /// Returns whether max_schema_miss key queries are out or queued, so that
    /// a schema to ask for waits for room: a record that names it parks until
    /// a query settles, and the ids a writer picks add no entry past the cap.
    /// A refused /sys/schema asks nothing, and a max_schema_miss of 0 frees no
    /// room, so neither waits (lib_x2cli's SchemaFullQ).
    fn schema_full_q(&self) -> bool {
        let n = self.n_asked();
        !self.refused && n > 0 && n >= self.max_schema_miss as usize
    }

    /// Puts schema ID, unknown, on the list of unknown schemas unless a parked
    /// event pins it, and forgets the oldest unknown schemas past
    /// max_schema_miss (lib_x2cli's SchemaUnknownList).  A writer picks the ids
    /// its records name, so the unknown ones are the entries a writer can grow;
    /// an id met again after it was forgotten is asked for again.  A pinned
    /// schema stays off the list, so a record that names more unknown schemas
    /// than max_schema_miss keeps them all until it goes out.  A schema that
    /// settles stays off the list too, since settle reads it after the
    /// delivery.  The caller holds ID, so ID itself stays: a max_schema_miss of
    /// 0 keeps one unknown schema.
    fn schema_unknown_list(&mut self, id: [u8; 16]) {
        self.unknown.retain(|u| *u != id);
        if self
            .entries
            .get(&id)
            .is_some_and(|e| e.pins == 0 && !e.settling)
        {
            self.unknown.push_back(id);
        }
        while self.unknown.len() > self.max_schema_miss as usize
            && self.unknown.front() != Some(&id)
        {
            let old = self.unknown.pop_front().expect("the list is not empty");
            self.trace.n_schema_evict += 1;
            self.entries.remove(&old);
        }
    }

    /// Keeps schema ID, just settled unknown, and stamps the time
    /// (lib_x2cli's SchemaUnknownKeep).
    fn schema_unknown_keep(&mut self, id: [u8; 16]) {
        if let Some(e) = self.entries.get_mut(&id) {
            e.unknown_at = Some(Instant::now());
        }
        self.schema_unknown_list(id);
    }

    /// Pins schema ID for the parked event whose pin list is PINS, since its
    /// walk names it, so it is not forgotten while the event waits
    /// (lib_x2cli's SchemaPin).  A pinned schema is never on the list of unknown
    /// schemas, so the first pin takes ID off it.
    fn schema_pin(&mut self, pins: &mut Vec<[u8; 16]>, id: [u8; 16]) {
        if let Some(e) = self.entries.get_mut(&id) {
            e.pins += 1;
            pins.push(id);
            if e.pins == 1 {
                self.unknown.retain(|u| *u != id);
            }
        }
    }

    /// Drops the N oldest pins of PINS, those of a walk before the last
    /// (lib_x2cli's ParkedUnpin).  An unknown schema that no parked event pins
    /// any more goes back on the list of unknown schemas.
    fn parked_unpin(&mut self, pins: &mut Vec<[u8; 16]>, n: usize) {
        for id in pins.drain(..n) {
            let Some(e) = self.entries.get_mut(&id) else {
                continue;
            };
            e.pins -= 1;
            if e.pins == 0 && e.state == State::Unknown {
                self.schema_unknown_list(id);
            }
        }
    }

    /// Delivers the parks that wait for room, oldest first, while fewer than
    /// max_schema_miss key queries are out or queued; a park whose event still
    /// finds no room waits again (lib_x2cli's SchemaRoomDrain).
    fn schema_room_drain(&mut self, c: &mut Client) {
        while !self.schema_full_q() {
            let Some(key) = self.room.pop_front() else {
                break;
            };
            self.deliver(c, key);
        }
    }

    /// Makes the entry of schema ID, unasked, when no record named it before
    /// (lib_x2cli's SchemaFind).  APPTYPE, when not 0, makes it the record of
    /// that type number, which /sys/schema keeps under appmsg/<type>.
    fn find(&mut self, id: [u8; 16], apptype: u32) {
        self.entries.entry(id).or_insert_with(|| Entry {
            apptype,
            state: State::Ask,
            ask: None,
            layout_id: [0; 16],
            msg: None,
            fields: Vec::new(),
            waiting: Vec::new(),
            unknown_at: None,
            answered: false,
            pins: 0,
            settling: false,
        });
    }

    /// Asks /sys/schema for schema ID now, or settles it unknown when the
    /// gateway refused the loader /sys/schema, or when max_schema_miss queries
    /// are already out, which get and miss let happen only while
    /// max_schema_miss is 0 (lib_x2cli's SchemaAsk).
    fn ask(&mut self, c: &mut Client, id: [u8; 16]) {
        let full = self.n_asked() >= self.max_schema_miss as usize;
        self.unknown.retain(|u| *u != id);
        let e = self
            .entries
            .get_mut(&id)
            .expect("an asked schema has an entry");
        e.answered = false;
        e.state = if self.refused || full {
            State::Unknown
        } else {
            State::Ask
        };
        if e.state == State::Ask {
            self.asks.push(id);
            self.ask_drain(c);
        } else {
            self.schema_unknown_keep(id);
        }
    }

    /// Returns whether schema ID has an entry, made when no record named it
    /// before and asked for at once (lib_x2cli's SchemaGet).  An entry that
    /// settled unknown with no answer (its query was not sent or failed) is
    /// asked for again when a record that arrived at SINCE names it
    /// ([`stale_q`]), unless /sys/schema was refused; one the gateway answered
    /// unknown stays so.  A schema to ask for while max_schema_miss queries are
    /// out gets no entry: get returns false and sets ROOM.  APPTYPE is as for
    /// find.
    fn get(
        &mut self,
        c: &mut Client,
        id: [u8; 16],
        apptype: u32,
        room: &mut bool,
        since: Instant,
    ) -> bool {
        let again = !self.refused
            && self
                .entries
                .get(&id)
                .is_some_and(|e| !e.answered && stale_q(e, since));
        let ask = !self.entries.contains_key(&id) || again;
        let wait = ask && self.schema_full_q();
        self.trace.n_schema_ask_full += u64::from(wait);
        *room = *room || wait;
        if ask && !wait {
            self.find(id, apptype);
            self.ask(c, id);
        }
        !wait && self.entries.contains_key(&id)
    }

    /// Sends the key query of every schema waiting to be asked for, once
    /// /sys/schema is open (lib_x2cli's SchemaAskDrain).
    fn ask_drain(&mut self, c: &mut Client) {
        let Some(sid) = self.sid else {
            return;
        };
        for id in std::mem::take(&mut self.asks) {
            let rid = c.request_id();
            let e = self
                .entries
                .get_mut(&id)
                .expect("an asked schema has an entry");
            e.ask = Some(rid);
            e.state = State::Asked;
            self.ask_by.insert(rid_key(rid), id);
            let key = if e.apptype != 0 {
                lib_x2prot::get_appmsg_key(e.apptype)
            } else {
                lib_x2prot::schema_id_text(&id)
            };
            let mut kbuf = Vec::new();
            Key {
                key: key.as_bytes(),
            }
            .encode_into(&mut kbuf);
            let mut frame = Vec::new();
            UGQueryKeyMsg {
                request_id: rid,
                stream_id: sid,
                key: &kbuf,
            }
            .encode_into(&mut frame);
            let _ = c.send(&frame);
        }
    }

    /// Settles schema ID in STATE, known or unknown: it leaves the ask lists,
    /// every park that waited for it is delivered, and so are the parks that
    /// wait for the room it frees (lib_x2cli's SchemaSettle).  ANSWERED says the
    /// gateway answered; a failed or unsent query settles unknown with no
    /// answer.  While the parks go on, ID is settling and stays off the list of
    /// unknown schemas, so no eviction in the delivery forgets it.
    fn settle(&mut self, c: &mut Client, id: [u8; 16], state: State, answered: bool) {
        let Some(e) = self.entries.get_mut(&id) else {
            return;
        };
        e.state = state;
        e.answered = answered;
        if state == State::Unknown {
            e.unknown_at = Some(Instant::now());
        }
        if let Some(rid) = e.ask.take() {
            self.ask_by.remove(&rid_key(rid));
        }
        let waiting = std::mem::take(&mut e.waiting);
        self.asks.retain(|a| *a != id);
        self.unknown.retain(|u| *u != id);
        e.settling = true;
        for key in waiting {
            self.deliver(c, key);
        }
        if let Some(e) = self.entries.get_mut(&id) {
            e.settling = false;
        }
        if state == State::Unknown {
            self.schema_unknown_keep(id);
        }
        self.schema_room_drain(c);
    }

    /// Settles schema ID unknown when it is still asked for: a key query that
    /// found nothing (ANSWERED), or failed (lib_x2cli's SchemaMissed).  An id
    /// /sys/schema does not hold now it never will, so an answered id is not
    /// asked for again; a failed query leaves it not answered, and get asks
    /// again for a record that arrives later ([`stale_q`]).
    fn missed(&mut self, c: &mut Client, id: [u8; 16], answered: bool) {
        if self.entries.get(&id).is_some_and(|e| !e.settled()) {
            self.settle(c, id, State::Unknown, answered);
        }
    }

    /// Returns the first schema the messages of the Txnmsg frame TXN need that
    /// has not settled, or None (lib_x2cli's SchemaMiss).  An app's message waits
    /// for the record of its cluster type number, then for the layout the record
    /// names.  A schema that waits for room has no entry, so it is no miss, and
    /// sets ROOM.  PINNER, when not None, is the pin list of the parked event
    /// the walk is of: it pins every schema the walk names, so none is
    /// forgotten before the event goes out (schema_unknown_list).  SINCE is when
    /// the event arrived ([`stale_q`]).
    fn miss(
        &mut self,
        c: &mut Client,
        txn: &[u8],
        room: &mut bool,
        mut pinner: Option<&mut Vec<[u8; 16]>>,
        since: Instant,
    ) -> Option<[u8; 16]> {
        let t = Txnmsg::decode(txn).ok()?;
        let mut ret = None;
        for msg in frames(t.payload) {
            let mut leaf_miss = None;
            let apptype = c.appmsg_cluster_type(msg);
            if apptype != 0 {
                let rid = lib_x2prot::get_appmsg_schema_id(apptype);
                let have = self.get(c, rid, apptype, room, since);
                if let (true, Some(p)) = (have, pinner.as_deref_mut()) {
                    self.schema_pin(p, rid);
                }
                // a number is known to its app once its record is acked, but the
                // loader's key query can reach a committer that does not hold the
                // record yet, so a number that settled unknown is asked again by a
                // later record that meets it ([`stale_q`])
                let stale = have && stale_q(&self.entries[&rid], since);
                let full = stale && self.schema_full_q();
                *room = *room || full;
                if stale && !full {
                    self.ask(c, rid);
                }
                let record = self.entries.get(&rid).cloned();
                let layout = match &record {
                    Some(r) if r.state == State::Known => {
                        let lid = r.layout_id;
                        let have = self.get(c, lid, 0, room, since);
                        if let (true, Some(p)) = (have, pinner.as_deref_mut()) {
                            self.schema_pin(p, lid);
                        }
                        have.then(|| (lid, self.entries[&lid].settled()))
                    }
                    _ => None,
                };
                if record.as_ref().is_some_and(|r| !r.settled()) {
                    leaf_miss = Some(rid);
                } else if let Some((lid, false)) = layout {
                    leaf_miss = Some(lid);
                }
            }
            ret = ret.or(leaf_miss);
        }
        ret
    }

    /// Returns the first schema that the event HELD needs and that has not
    /// settled, or None, and sets ROOM when a schema it needs waits for room
    /// (lib_x2cli's ParkedMiss).  ROOM, PINNER and SINCE are as for
    /// [`Schema::miss`].
    fn parked_miss(
        &mut self,
        c: &mut Client,
        held: &Held,
        room: &mut bool,
        mut pinner: Option<&mut Vec<[u8; 16]>>,
        since: Instant,
    ) -> Option<[u8; 16]> {
        match held.event() {
            Event::Records(m) => {
                let txn = m.txnmsg.to_vec();
                self.miss(c, &txn, room, pinner, since)
            }
            Event::GwMsg(m) => {
                let answer = GUQueryRecMsg::decode(m.msg).ok()?.rec.to_vec();
                let mut ret = None;
                for rec in frames(&answer) {
                    if msg_type(rec) == Txnmsg::TYPE {
                        let m = self.miss(c, rec, room, pinner.as_deref_mut(), since);
                        ret = ret.or(m);
                    }
                }
                ret
            }
            _ => None,
        }
    }

    /// Puts HELD behind the events held for request KEY, making a park that
    /// waits for MISS, or for room when ROOM is set and MISS is None, when none
    /// holds any, and returns whether it did.  ARRIVED is when HELD came.
    fn park(
        &mut self,
        key: (u32, u64),
        held: Held,
        miss: Option<[u8; 16]>,
        room: bool,
        arrived: Instant,
    ) -> bool {
        if !self.parks.contains_key(&key) {
            if miss.is_none() && !room {
                return false;
            }
            self.park_hold(key, miss);
            self.parks.insert(key, Vec::new());
        }
        self.parks
            .get_mut(&key)
            .expect("the park is there")
            .push(Parked {
                held,
                arrived,
                pins: Vec::new(),
            });
        true
    }

    /// Makes park KEY wait for MISS, delivered when that schema settles, or
    /// with MISS None for room, delivered when a key query settles
    /// (lib_x2cli's ParkHold).
    fn park_hold(&mut self, key: (u32, u64), miss: Option<[u8; 16]>) {
        match miss {
            Some(miss) => self
                .entries
                .get_mut(&miss)
                .expect("a missing schema has an entry")
                .waiting
                .push(key),
            None => self.room.push_back(key),
        }
    }

    /// Hands on the events of park KEY in order, up to the first that needs a
    /// schema still missing or room (lib_x2cli's ParkDeliver).  The walk of an
    /// event pins the schemas it names before it unpins those of its walk
    /// before, so a schema both walks name is never forgotten in between.
    fn deliver(&mut self, c: &mut Client, key: (u32, u64)) {
        while let Some(first) = self.parks.get(&key).and_then(|p| p.first()).cloned() {
            let mut room = false;
            let mut pins = first.pins.clone();
            let nold = pins.len();
            let miss = self.parked_miss(c, &first.held, &mut room, Some(&mut pins), first.arrived);
            self.parked_unpin(&mut pins, nold);
            if miss.is_some() || room {
                self.parks.get_mut(&key).expect("the park is there")[0].pins = pins;
                self.park_hold(key, miss);
                return;
            }
            let n = pins.len();
            self.parked_unpin(&mut pins, n);
            self.parks
                .get_mut(&key)
                .expect("the park is there")
                .remove(0);
            self.out.push(first.held);
        }
        self.parks.remove(&key);
    }

    /// Learns KEYED, the /sys/schema record of the type number APPTYPE
    /// (lib_x2cli's AppmsgLearn).  The record settles the number known, and one
    /// that names another number, or no row, settles it unknown.  A record that
    /// no record named before is learned unasked.
    fn learn_appmsg(&mut self, c: &mut Client, apptype: u32, keyed: &KeyedMsg<'_>) {
        let ssim = if keyed.flags.del() {
            None
        } else {
            SsimMsg::decode(keyed.payload).ok()
        };
        let tup = algo_lib::Tuple::read(
            &ssim
                .map(|m| String::from_utf8_lossy(m.data).into_owned())
                .unwrap_or_default(),
        );
        let layout = algo_lib::read_uuid(tup.get("appmsg"));
        let read =
            tup.head == "x2db.appmsg" && lib_x2prot::read_appmsg_type(tup.get("type")) == apptype;
        let rid = lib_x2prot::get_appmsg_schema_id(apptype);
        self.find(rid, apptype);
        match layout {
            Some(lid) if read => {
                self.entries
                    .get_mut(&rid)
                    .expect("the record has an entry")
                    .layout_id = lid;
                self.settle(c, rid, State::Known, true);
            }
            _ => self.settle(c, rid, State::Unknown, true),
        }
    }

    /// Learns MSG, the schema /sys/schema holds under key ID (SchemaLearn).  A
    /// schema whose key is not the id of its own text settles unknown.  A
    /// schema that no record named before is learned unasked, and one already
    /// settled stays as it is.
    fn learn_schema(&mut self, c: &mut Client, id: [u8; 16], msg: &SchemaMsg<'_>) {
        self.find(id, 0);
        if self.entries[&id].settled() {
            return;
        }
        let badid = lib_x2prot::get_schema_id(msg.kind.value, msg.name, msg.text) != id;
        if !badid && msg.kind == x2gen::x2::Schemakind::openacr {
            let (name, text) = (
                String::from_utf8_lossy(msg.name),
                String::from_utf8_lossy(msg.text),
            );
            if let Some((layout, fields)) = layout_load(&name, &text) {
                let e = self.entries.get_mut(&id).expect("the layout has an entry");
                e.msg = Some(layout);
                e.fields = fields;
            }
        }
        self.settle(
            c,
            id,
            if badid { State::Unknown } else { State::Known },
            true,
        );
    }

    /// Learns each record of ANSWER, the records of an answer to a key query of
    /// the loader's.
    fn learn_answer(&mut self, c: &mut Client, answer: &[u8]) {
        for rec in frames(answer) {
            let keyeds = if let Ok(t) = Txnmsg::decode(rec) {
                frames(t.payload)
            } else if msg_type(rec) == KeyedMsg::TYPE {
                vec![rec]
            } else {
                Vec::new()
            };
            for k in keyeds {
                let Ok(keyed) = KeyedMsg::decode(k) else {
                    continue;
                };
                let key = String::from_utf8_lossy(keyed.key).into_owned();
                if let Some(apptype) = lib_x2prot::appmsg_key_maybe(&key) {
                    self.learn_appmsg(c, apptype, &keyed);
                } else if let Some(id) = algo_lib::read_uuid(&key) {
                    match (!keyed.flags.del())
                        .then(|| SchemaMsg::decode(keyed.payload).ok())
                        .flatten()
                    {
                        Some(schema) => self.learn_schema(c, id, &schema),
                        None => self.missed(c, id, true),
                    }
                }
            }
        }
    }

    /// Takes event EV of client C, and returns the events the app acts on, in
    /// order.  The loader's own events -- the open of /sys/schema, its key
    /// queries and their answers -- return none.  A fetched record, or a query
    /// answer, that needs a schema not settled yet is held back with every later
    /// event of its request, and the events a settled schema releases return
    /// with the event that settled it.  The first login opens /sys/schema for
    /// read; the x2cli library opens it again after a lost connection.
    pub fn handle(&mut self, c: &mut Client, ev: &Event<'_>) -> Vec<Held> {
        self.out.clear();
        let mine = |id: RequestId, open: Option<RequestId>| open == Some(id);
        match ev {
            Event::AuthOk { .. } => {
                if self.open.is_none() {
                    let rid = c.request_id();
                    self.open = Some(rid);
                    let _ = c.open(rid, b"/sys/schema", Openmode::read, 0);
                }
                self.out.push(Held::of(ev));
            }
            Event::Opened(m) if mine(m.request_id, self.open) => {
                self.sid = Some(m.stream_id);
                self.ask_drain(c);
            }
            Event::OpenEnd(m) if mine(m.request_id, self.open) => {}
            Event::Disconnected { .. } => {
                // a key query out on the lost connection is answered nowhere,
                // so it is asked again once /sys/schema opens again
                for (_, id) in std::mem::take(&mut self.ask_by) {
                    if let Some(e) = self.entries.get_mut(&id) {
                        e.ask = None;
                        e.state = State::Ask;
                        self.asks.push(id);
                    }
                }
                self.sid = None;
                self.out.push(Held::of(ev));
            }
            Event::GwError(m) if mine(m.request_id, self.open) => {
                self.refused = true;
                let all: Vec<[u8; 16]> = self
                    .asks
                    .iter()
                    .copied()
                    .chain(self.ask_by.values().copied())
                    .collect();
                for id in all {
                    self.missed(c, id, false);
                }
            }
            Event::GwError(m) if self.ask_by.contains_key(&rid_key(m.request_id)) => {
                let id = self.ask_by[&rid_key(m.request_id)];
                self.missed(c, id, false);
            }
            Event::GwMsg(m) => self.gw_msg(c, ev, m.msg),
            Event::Records(m) => {
                let mut room = false;
                let now = Instant::now();
                let miss = self.miss(c, m.txnmsg, &mut room, None, now);
                if !self.park(rid_key(m.request_id), Held::of(ev), miss, room, now) {
                    self.out.push(Held::of(ev));
                }
            }
            Event::FetchEnd(m) => {
                if !self.park(
                    rid_key(m.request_id),
                    Held::of(ev),
                    None,
                    false,
                    Instant::now(),
                ) {
                    self.out.push(Held::of(ev));
                }
            }
            Event::Gap(m) => {
                if !self.park(
                    rid_key(m.request_id),
                    Held::of(ev),
                    None,
                    false,
                    Instant::now(),
                ) {
                    self.out.push(Held::of(ev));
                }
            }
            _ => self.out.push(Held::of(ev)),
        }
        std::mem::take(&mut self.out)
    }

    /// Takes the gateway message MSG of event EV.  An answer to a key query of
    /// the loader's is the loader's, and so is its end, which settles a schema
    /// still asked unknown.  An answer to the app's query is held back while one
    /// of its records needs a schema, and its end behind it (SchemaQueryEnd).
    fn gw_msg(&mut self, c: &mut Client, ev: &Event<'_>, msg: &[u8]) {
        let answer = GUQueryRecMsg::decode(msg).ok();
        let end = GUEndRequestMsg::decode(msg).ok();
        let rid = answer
            .as_ref()
            .map(|a| a.request_id)
            .or(end.as_ref().map(|e| e.request_id));
        let ours = rid.and_then(|r| self.ask_by.get(&rid_key(r)).copied());
        match (rid, ours, answer) {
            (_, Some(_), Some(answer)) => {
                let rec = answer.rec.to_vec();
                self.learn_answer(c, &rec);
            }
            (_, Some(id), None) => self.missed(c, id, true),
            (Some(r), None, answer) => {
                let held = Held::of(ev);
                let mut room = false;
                let now = Instant::now();
                let miss = if answer.is_some() {
                    self.parked_miss(c, &held, &mut room, None, now)
                } else {
                    None
                };
                if !self.park(rid_key(r), held.clone(), miss, room, now) {
                    self.out.push(held);
                }
            }
            _ => self.out.push(Held::of(ev)),
        }
    }

    /// Returns the field at PATH of MSG, the bytes of a message the app read on
    /// client C, a payload or a wrapper around one, with the value as WANT asks
    /// for it: a kind, or Fieldkind::any for any type (lib_x2cli's FieldGet).  A
    /// field reads as absent, with the reason, when no field is at the path, when
    /// its value is of another type or is no scalar, and when the payload does
    /// not decode.
    pub fn field(&self, c: &Client, msg: &[u8], path: &str, want: Fieldkind) -> Fieldval {
        let ret = self.find_field(c, msg, path);
        if ret.absent == Absent::none && want != Fieldkind::any && ret.kind != want {
            absent(Absent::mismatch)
        } else {
            ret
        }
    }

    /// Reads PATH out of MSG on client C, looking through every wrapper on the
    /// way (lib_x2cli's FindField).
    fn find_field(&self, c: &Client, msg: &[u8], path: &str) -> Fieldval {
        let attr = path.strip_prefix('@');
        let mut msg = msg;
        loop {
            if msg.len() < 8 {
                return absent(Absent::missing);
            }
            let typ = msg_type(msg);
            let payload = match typ {
                KeyedMsg::TYPE => match KeyedMsg::decode(msg) {
                    Ok(k) if attr == Some("key") => return string(k.key),
                    Ok(k) => k.payload,
                    Err(_) => return absent(Absent::unparsed),
                },
                HeadersMsg::TYPE => match HeadersMsg::decode(msg) {
                    Ok(h) => match attr.and_then(|a| find_header(h.hdr, a)) {
                        Some(v) => return string(v),
                        None => h.payload,
                    },
                    Err(_) => return absent(Absent::unparsed),
                },
                EventTimeMsg::TYPE => match EventTimeMsg::decode(msg) {
                    Ok(d) => d.payload,
                    Err(_) => return absent(Absent::unparsed),
                },
                _ if attr.is_some() => return absent(Absent::missing),
                RawMsg::TYPE | TextMsg::TYPE => {
                    let data = RawMsg::decode(msg)
                        .map(|m| m.data)
                        .or(TextMsg::decode(msg).map(|m| m.data));
                    return match data {
                        Ok(d) if path.is_empty() => string(d),
                        Ok(_) => absent(Absent::missing),
                        Err(_) => absent(Absent::unparsed),
                    };
                }
                _ => {
                    let apptype = c.appmsg_cluster_type(msg);
                    if apptype == 0 {
                        // a JSON, Avro or protobuf body is not decoded here, and
                        // every other message is no payload format a field read
                        // reads
                        return absent(Absent::unparsed);
                    }
                    // an app's message: its type number names a record on
                    // /sys/schema, and the record names the layout
                    let layout = self
                        .entries
                        .get(&lib_x2prot::get_appmsg_schema_id(apptype))
                        .filter(|r| r.state == State::Known)
                        .and_then(|r| self.entries.get(&r.layout_id));
                    return openacr_field(msg, apptype, layout, path);
                }
            };
            match frames(payload).first() {
                Some(inner) => msg = inner,
                None => return absent(Absent::missing),
            }
        }
    }
}

/// Loads the openacr layout TEXT of ctype NAME (lib_x2cli's LayoutLoad), and
/// returns its gendb.msg row and its fields, or None when the text does not
/// parse.
fn layout_load(name: &str, text: &str) -> Option<(Msg, Vec<Msgfield>)> {
    let (msg, why) = lib_x2prot::openacr_msg_maybe(name, text);
    if !why.is_empty() {
        return None;
    }
    let mut fields = Vec::new();
    for line in text.split('\n').skip(1).filter(|l| !l.is_empty()) {
        let row = lib_x2prot::read_msgfield(line)?;
        if row.msg() != msg.ctype {
            return None;
        }
        fields.push(row);
    }
    Some((msg, fields))
}

/// Reads the field at PATH of BODY, an app's openacr message whose type number
/// on the cluster is MSGTYPE, by the entry LAYOUT, None when the loader holds
/// none (lib_x2cli's OpenacrField).
fn openacr_field(body: &[u8], msgtype: u32, layout: Option<&Entry>, path: &str) -> Fieldval {
    let Some(layout) = layout.filter(|l| l.msg.is_some()) else {
        return absent(Absent::unparsed);
    };
    let Some(row) = layout.fields.iter().find(|f| f.name() == path) else {
        return absent(Absent::missing);
    };
    // the reads check the header's type against the field's, and a record
    // reaches the app under the app's own number
    let mut msg = body.to_vec();
    msg[..4].copy_from_slice(&msgtype.to_le_bytes());
    let fld = lib_x2prot::openacr_field_fill(row, msgtype);
    let len = (u32::from_le_bytes([msg[4], msg[5], msg[6], msg[7]]) as usize).min(msg.len()) as i64;
    let fixed = fld.fldtype == Fldtype::fixed;
    let inside = fld.offset >= 0 && fld.width >= 0 && fld.offset as i64 + fld.width as i64 <= len;
    let at = inside.then(|| &msg[fld.offset as usize..(fld.offset + fld.width) as usize]);
    let unparsed = absent(Absent::unparsed);
    let arg = fld.arg.as_str();
    if lib_x2prot::indexfld_int_q(&fld) {
        return match lib_x2prot::indexfld_id_maybe(&fld, &msg) {
            Some(v) => Fieldval {
                kind: Fieldkind::int_,
                i: v as i64,
                ..Fieldval::default()
            },
            None => unparsed,
        };
    }
    if fixed && matches!(arg, "i8" | "i16" | "i32" | "i64") && (1..=8).contains(&fld.width) {
        let Some(at) = at else {
            return unparsed;
        };
        let mut raw = 0u64;
        for (i, b) in at.iter().enumerate() {
            raw |= (*b as u64) << (8 * i);
        }
        let shift = 64 - 8 * fld.width as u32;
        return Fieldval {
            kind: Fieldkind::int_,
            i: ((raw << shift) as i64) >> shift,
            ..Fieldval::default()
        };
    }
    if fixed && arg == "bool" && fld.width == 1 {
        let Some(at) = at else {
            return unparsed;
        };
        return Fieldval {
            kind: Fieldkind::bool_,
            i: i64::from(at[0] != 0),
            ..Fieldval::default()
        };
    }
    if fixed
        && matches!(arg, "f32" | "float" | "f64" | "double")
        && (fld.width == 4 || fld.width == 8)
    {
        let Some(at) = at else {
            return unparsed;
        };
        let d = if fld.width == 4 {
            f32::from_le_bytes([at[0], at[1], at[2], at[3]]) as f64
        } else {
            f64::from_le_bytes(at.try_into().expect("eight bytes"))
        };
        return Fieldval {
            kind: Fieldkind::float_,
            d,
            ..Fieldval::default()
        };
    }
    if lib_x2prot::indexfld_bytes_q(&fld) {
        return match lib_x2prot::indexfld_key_maybe(&fld, &msg) {
            Some(key) => string(&key),
            None => unparsed,
        };
    }
    absent(Absent::mismatch)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::x2cli::{Config, X2cli};
    use x2gen::ams::ProcId;
    use x2gen::x2::{UAGwErrorMsg, UAGwMsg, UARecordsMsg};

    /// Returns a record of an app message whose cluster type number is TYP,
    /// as a fetch of request REQ delivers it.
    fn records(req: u64, typ: u32) -> Held {
        records_of(req, &[typ])
    }

    /// Returns a record of one app message per type number of TYPS, as a fetch
    /// of request REQ delivers it.
    fn records_of(req: u64, typs: &[u32]) -> Held {
        let mut msg = Vec::new();
        for typ in typs {
            msg.extend_from_slice(&typ.to_le_bytes());
            msg.extend_from_slice(&8u32.to_le_bytes());
        }
        let mut txn = Vec::new();
        Txnmsg {
            nmsg: typs.len() as u16,
            payload: &msg,
            ..Default::default()
        }
        .encode_into(&mut txn);
        let rec = UARecordsMsg {
            request_id: RequestId {
                proc_id: ProcId::default(),
                value: req,
            },
            skip: 0,
            txnmsg: &txn,
        };
        let mut frame = Vec::new();
        rec.encode_into(&mut frame);
        Held {
            frame,
            addr: String::new(),
            error: String::new(),
        }
    }

    /// Returns the request id value of the fetch record HELD came on.
    fn req_of(held: &Held) -> u64 {
        match held.event() {
            Event::Records(m) => m.request_id.value,
            _ => panic!("a fetch record"),
        }
    }

    // Name more fresh type numbers than max_schema_miss while no key query
    // is answered, and check that the loader bounds its queries, its unknown
    // schemas and its parks as lib_x2cli does (SchemaFullQ, SchemaUnknownKeep,
    // SchemaRoomDrain):
    // 1. Make a loader of max_schema_miss 2 whose /sys/schema is open, and
    //    five fetch records, each of its own request, that name five fresh
    //    type numbers.
    // 2. Hand it the five records.
    // 3. Check that two key queries are out, two entries exist, three parks
    //    wait for room, three asks found the table full, and no record
    //    reached the app.
    // 4. Settle the schema of each record unknown, in the order asked, and
    //    after each settle check that at most two queries are out, at most
    //    two entries are unknown, at most four entries exist, and that the settle delivered the record
    //    of the schema it settled.
    // 5. Check that the records reached the app in the order they arrived,
    //    that three unknown schemas were forgotten, and that no park is left.
    #[test]
    fn a_writer_picking_schema_ids_grows_no_more_than_max_schema_miss() {
        let mut c = Client::new(X2cli::new(Config::default()), ProcId::default());
        let mut s = Schema::new();
        s.set_max_schema_miss(2);
        s.sid = Some(StreamId::default());
        let types: Vec<u32> = (0..5).map(|i| 0x8000_0100 + i).collect();
        let reqs: Vec<u64> = (0..5).map(|i| 100_000 + i).collect();
        for (req, typ) in reqs.iter().zip(&types) {
            let held = records(*req, *typ);
            let out = s.handle(&mut c, &held.event());
            assert!(out.is_empty());
        }
        assert_eq!(s.ask_by.len(), 2);
        assert_eq!(s.asks.len(), 0);
        assert_eq!(s.entries.len(), 2);
        assert_eq!(s.room.len(), 3);
        assert_eq!(s.trace().n_schema_ask_full, 3);
        let mut got = Vec::new();
        for (i, typ) in types.iter().enumerate() {
            let id = lib_x2prot::get_appmsg_schema_id(*typ);
            let rid = s
                .ask_by
                .iter()
                .find(|(_, v)| **v == id)
                .map(|(k, _)| *k)
                .expect("a key query is out for the schema");
            let mut frame = Vec::new();
            UAGwErrorMsg {
                request_id: RequestId {
                    proc_id: ProcId { value: rid.0 },
                    value: rid.1,
                },
                ..Default::default()
            }
            .encode_into(&mut frame);
            let ev = Event::decode(&frame, "", "").unwrap();
            let out = s.handle(&mut c, &ev);
            assert!(s.n_asked() <= 2, "{} queries out", s.n_asked());
            assert!(s.unknown.len() <= 2, "{} unknown", s.unknown.len());
            assert!(s.entries.len() <= 4, "{} entries", s.entries.len());
            assert_eq!(out.len(), 1, "settle {i} delivers its record");
            got.push(req_of(&out[0]));
        }
        assert_eq!(got, reqs);
        assert_eq!(s.trace().n_schema_evict, 3);
        assert_eq!(s.unknown.len(), 2);
        assert!(s.parks.is_empty() && s.room.is_empty());
    }

    // Hand the loader one record that names more unknown schemas than
    // max_schema_miss, and check that it reaches the app, and that a max_schema_miss
    // of 0 keeps the schema it returns (lib_x2cli.SchemaWalkResume):
    // 1. Make a loader of max_schema_miss 2 whose /sys/schema is open, and hand it
    //    one record of five messages that name five fresh type numbers.
    // 2. Settle the first schema asked unknown, until none is asked, at most 20
    //    times.
    // 3. Check that five key queries ended, that the record reached the app once,
    //    that no park is left, and that three unknown schemas were forgotten.
    // 4. Set max_schema_miss to 0 and hand it a record of one new type number.
    //    Check that the record reaches the app at once, and that its schema is the
    //    one unknown schema kept.
    #[test]
    fn a_record_naming_more_unknown_schemas_than_max_schema_miss_is_delivered() {
        let mut c = Client::new(X2cli::new(Config::default()), ProcId::default());
        let mut s = Schema::new();
        s.set_max_schema_miss(2);
        s.sid = Some(StreamId::default());
        let types: Vec<u32> = (0..5).map(|i| 0x8000_0200 + i).collect();
        let held = records_of(200_000, &types);
        assert!(s.handle(&mut c, &held.event()).is_empty());
        let mut got = Vec::new();
        let mut ended = 0;
        while ended < 20 && !s.ask_by.is_empty() {
            let (rid, _) = s
                .ask_by
                .iter()
                .map(|(k, v)| (*k, *v))
                .min_by_key(|(_, v)| {
                    types
                        .iter()
                        .position(|t| lib_x2prot::get_appmsg_schema_id(*t) == *v)
                })
                .expect("a key query is out");
            let mut frame = Vec::new();
            UAGwErrorMsg {
                request_id: RequestId {
                    proc_id: ProcId { value: rid.0 },
                    value: rid.1,
                },
                ..Default::default()
            }
            .encode_into(&mut frame);
            let ev = Event::decode(&frame, "", "").unwrap();
            got.extend(s.handle(&mut c, &ev));
            ended += 1;
        }
        assert_eq!(ended, 5);
        assert_eq!(got.len(), 1);
        assert_eq!(req_of(&got[0]), 200_000);
        assert!(s.parks.is_empty() && s.room.is_empty());
        assert_eq!(s.trace().n_schema_evict, 3);
        s.set_max_schema_miss(0);
        let held = records(200_001, 0x8000_0300);
        let out = s.handle(&mut c, &held.event());
        assert_eq!(out.len(), 1);
        assert_eq!(s.unknown.len(), 1);
        assert_eq!(s.entries.len(), 1);
        assert_eq!(s.n_asked(), 0);
    }

    // Hand the loader a record of two type numbers, end the query of the first as
    // unknown while the record waits, and check that the record does not ask for
    // the first again, but a later record does (lib_x2cli.SchemaWalkResume,
    // steps 5-7):
    // 1. Make a loader of max_schema_miss 2 whose /sys/schema is open, and hand it
    //    a record of two fresh type numbers.  Check that two key queries are out.
    // 2. End the first query as unknown, then date the record's arrival 3 seconds
    //    back and the first schema's unknown state 2 seconds back.
    // 3. End the second query.  Check that the record reaches the app, that no
    //    park is left, that the first schema is still unknown, and that no key
    //    query is out.
    // 4. Hand it a record of the first type number.  Check that it waits, and that
    //    a key query for the first schema is out, since it settled before the
    //    record came.
    // 5. End that query, and check that the record reaches the app.
    #[test]
    fn a_walk_asks_again_only_for_a_schema_that_settled_before_the_record_came() {
        let mut c = Client::new(X2cli::new(Config::default()), ProcId::default());
        let mut s = Schema::new();
        s.set_max_schema_miss(2);
        s.sid = Some(StreamId::default());
        let types = [0x8000_0400u32, 0x8000_0401];
        let ids: Vec<[u8; 16]> = types
            .iter()
            .map(|t| lib_x2prot::get_appmsg_schema_id(*t))
            .collect();
        let end = |s: &mut Schema, c: &mut Client, id: [u8; 16]| {
            let rid = s
                .ask_by
                .iter()
                .find(|(_, v)| **v == id)
                .map(|(k, _)| *k)
                .expect("a key query is out for the schema");
            let mut frame = Vec::new();
            UAGwErrorMsg {
                request_id: RequestId {
                    proc_id: ProcId { value: rid.0 },
                    value: rid.1,
                },
                ..Default::default()
            }
            .encode_into(&mut frame);
            let ev = Event::decode(&frame, "", "").unwrap();
            s.handle(c, &ev)
        };
        let held = records_of(300_000, &types);
        assert!(s.handle(&mut c, &held.event()).is_empty());
        assert_eq!(s.ask_by.len(), 2);
        assert!(end(&mut s, &mut c, ids[0]).is_empty());
        for p in s.parks.values_mut().flatten() {
            p.arrived -= Duration::from_secs(3);
        }
        let e = s.entries.get_mut(&ids[0]).unwrap();
        e.unknown_at = Some(Instant::now() - Duration::from_secs(2));
        let out = end(&mut s, &mut c, ids[1]);
        assert_eq!(out.len(), 1);
        assert_eq!(req_of(&out[0]), 300_000);
        assert!(s.parks.is_empty());
        assert_eq!(s.entries[&ids[0]].state, State::Unknown);
        assert_eq!(s.n_asked(), 0);
        let held = records(300_001, types[0]);
        assert!(s.handle(&mut c, &held.event()).is_empty());
        assert_eq!(s.ask_by.values().copied().collect::<Vec<_>>(), vec![ids[0]]);
        let out = end(&mut s, &mut c, ids[0]);
        assert_eq!(out.len(), 1);
        assert_eq!(req_of(&out[0]), 300_001);
    }

    // Settle a layout unknown by a gateway error or by an end, hand a later
    // record that names it, and check that the loader asks again only after the
    // error (lib_x2cli's SchemaGet: the again rule, FSchema.answered):
    // 1. Make a loader whose /sys/schema is open, hand it a record of one type
    //    number, and settle the number's record known, naming a layout.  Check
    //    that the layout's key query is out.
    // 2. Fail that query with a gateway error, or end it with no record.  Check
    //    that the record reaches the app.
    // 3. Date the layout's unknown state 2 seconds back, and hand a record of
    //    the same type number.  Check that, after the error, a key query for the
    //    layout is out and the record waits, and that, after the end, no query
    //    is out and the record reaches the app.
    #[test]
    fn a_layout_whose_query_failed_is_asked_again_and_one_that_ended_is_not() {
        for answered in [false, true] {
            let mut c = Client::new(X2cli::new(Config::default()), ProcId::default());
            let mut s = Schema::new();
            s.sid = Some(StreamId::default());
            let typ = 0x8000_0500u32;
            let rid = lib_x2prot::get_appmsg_schema_id(typ);
            let lid = [7u8; 16];
            let held = records(400_000, typ);
            assert!(s.handle(&mut c, &held.event()).is_empty());
            s.entries.get_mut(&rid).unwrap().layout_id = lid;
            s.settle(&mut c, rid, State::Known, true);
            assert_eq!(s.ask_by.values().copied().collect::<Vec<_>>(), vec![lid]);
            let qrid = *s.ask_by.keys().next().unwrap();
            let mut frame = Vec::new();
            let ev = if answered {
                let mut inner = Vec::new();
                GUEndRequestMsg {
                    request_id: RequestId {
                        proc_id: ProcId { value: qrid.0 },
                        value: qrid.1,
                    },
                    ..Default::default()
                }
                .encode_into(&mut inner);
                UAGwMsg { msg: &inner }.encode_into(&mut frame);
                Event::decode(&frame, "", "").unwrap()
            } else {
                UAGwErrorMsg {
                    request_id: RequestId {
                        proc_id: ProcId { value: qrid.0 },
                        value: qrid.1,
                    },
                    ..Default::default()
                }
                .encode_into(&mut frame);
                Event::decode(&frame, "", "").unwrap()
            };
            let out = s.handle(&mut c, &ev);
            assert_eq!(out.len(), 1);
            assert_eq!(req_of(&out[0]), 400_000);
            assert_eq!(s.entries[&lid].state, State::Unknown);
            assert_eq!(s.entries[&lid].answered, answered);
            s.entries.get_mut(&lid).unwrap().unknown_at =
                Some(Instant::now() - Duration::from_secs(2));
            let held = records(400_001, typ);
            let out = s.handle(&mut c, &held.event());
            if answered {
                assert_eq!(out.len(), 1);
                assert_eq!(req_of(&out[0]), 400_001);
                assert!(s.ask_by.is_empty());
            } else {
                assert!(out.is_empty());
                assert_eq!(s.ask_by.values().copied().collect::<Vec<_>>(), vec![lid]);
            }
        }
    }
}
