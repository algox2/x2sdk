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
//! found is asked again by a record that meets it a second or more later, since
//! the key query may have reached a committer that did not hold the row yet.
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

use std::collections::HashMap;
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
    /// /sys/schema holds none, or the read of it failed.  A type number's
    /// record is asked again by a record that meets it a second or more
    /// later.
    Unknown,
}

/// How long a type number's record stays unknown before a record that meets
/// it asks again.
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
}

impl Entry {
    fn settled(&self) -> bool {
        matches!(self.state, State::Known | State::Unknown)
    }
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

/// Loads the openacr layouts of the app messages an app reads, from
/// /sys/schema, and reads their fields ([`Schema::field`]).  Hand it every
/// event of the client ([`Schema::handle`]), and act on the events it returns.
/// Its requests take ids from the client's request_id(), as the app's do.
#[derive(Debug, Default)]
pub struct Schema {
    open: Option<RequestId>,
    sid: Option<StreamId>,
    refused: bool,
    entries: HashMap<[u8; 16], Entry>,
    asks: Vec<[u8; 16]>,
    ask_by: HashMap<(u32, u64), [u8; 16]>,
    parks: HashMap<(u32, u64), Vec<Held>>,
    out: Vec<Held>,
}

impl Schema {
    /// Returns a loader that knows no schema yet.
    pub fn new() -> Schema {
        Schema::default()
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
        });
    }

    /// Asks /sys/schema for schema ID now, or settles it unknown when the
    /// gateway refused the loader /sys/schema (lib_x2cli's SchemaAsk).
    fn ask(&mut self, c: &mut Client, id: [u8; 16]) {
        let e = self
            .entries
            .get_mut(&id)
            .expect("an asked schema has an entry");
        e.state = if self.refused {
            State::Unknown
        } else {
            State::Ask
        };
        if e.state == State::Ask {
            self.asks.push(id);
            self.ask_drain(c);
        }
    }

    /// Returns the entry of schema ID, made when no record named it before and
    /// asked for at once (lib_x2cli's SchemaGet).  APPTYPE is as for find.
    fn get(&mut self, c: &mut Client, id: [u8; 16], apptype: u32) -> &Entry {
        if !self.entries.contains_key(&id) {
            self.find(id, apptype);
            self.ask(c, id);
        }
        &self.entries[&id]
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

    /// Settles schema ID in STATE, and hands on every park that waited for it
    /// (lib_x2cli's SchemaSettle).
    fn settle(&mut self, c: &mut Client, id: [u8; 16], state: State) {
        let Some(e) = self.entries.get_mut(&id) else {
            return;
        };
        e.state = state;
        if state == State::Unknown {
            e.unknown_at = Some(Instant::now());
        }
        if let Some(rid) = e.ask.take() {
            self.ask_by.remove(&rid_key(rid));
        }
        let waiting = std::mem::take(&mut e.waiting);
        self.asks.retain(|a| *a != id);
        for key in waiting {
            self.deliver(c, key);
        }
    }

    /// Settles schema ID unknown when it is still asked for (SchemaMissed).
    fn missed(&mut self, c: &mut Client, id: [u8; 16]) {
        if self.entries.get(&id).is_some_and(|e| !e.settled()) {
            self.settle(c, id, State::Unknown);
        }
    }

    /// Returns the first schema the messages of the Txnmsg frame TXN need that
    /// has not settled, or None (lib_x2cli's SchemaMiss).  An app's message waits
    /// for the record of its cluster type number, then for the layout the record
    /// names.
    fn miss(&mut self, c: &mut Client, txn: &[u8]) -> Option<[u8; 16]> {
        let t = Txnmsg::decode(txn).ok()?;
        let mut ret = None;
        for msg in frames(t.payload) {
            let apptype = c.appmsg_cluster_type(msg);
            if apptype == 0 {
                continue;
            }
            let rid = lib_x2prot::get_appmsg_schema_id(apptype);
            // a number is known to its app once its record is acked, but the
            // loader's key query can reach a committer that does not hold the
            // record yet, so a number that settled unknown is asked again by a
            // record that meets it a second or more later
            let stale = self.get(c, rid, apptype).state == State::Unknown
                && self.entries[&rid]
                    .unknown_at
                    .is_some_and(|t| t.elapsed() >= REASK);
            if stale {
                self.ask(c, rid);
            }
            let record = self.entries[&rid].clone();
            let layout = if record.state == State::Known {
                let lid = record.layout_id;
                Some((lid, self.get(c, lid, 0).settled()))
            } else {
                None
            };
            if ret.is_none() && !record.settled() {
                ret = Some(rid);
            } else if ret.is_none()
                && let Some((lid, false)) = layout
            {
                ret = Some(lid);
            }
        }
        ret
    }

    /// Returns the first schema that the event HELD needs and that has not
    /// settled, or None (lib_x2cli's ParkedMiss).
    fn parked_miss(&mut self, c: &mut Client, held: &Held) -> Option<[u8; 16]> {
        match held.event() {
            Event::Records(m) => {
                let txn = m.txnmsg.to_vec();
                self.miss(c, &txn)
            }
            Event::GwMsg(m) => {
                let answer = GUQueryRecMsg::decode(m.msg).ok()?.rec.to_vec();
                let mut ret = None;
                for rec in frames(&answer) {
                    if msg_type(rec) == Txnmsg::TYPE {
                        let m = self.miss(c, rec);
                        ret = ret.or(m);
                    }
                }
                ret
            }
            _ => None,
        }
    }

    /// Puts HELD behind the events held for request KEY, making a park that
    /// waits for MISS when none holds any, and returns whether it did.
    fn park(&mut self, key: (u32, u64), held: Held, miss: Option<[u8; 16]>) -> bool {
        if !self.parks.contains_key(&key) {
            let Some(miss) = miss else {
                return false;
            };
            self.entries
                .get_mut(&miss)
                .expect("a missing schema has an entry")
                .waiting
                .push(key);
            self.parks.insert(key, Vec::new());
        }
        self.parks
            .get_mut(&key)
            .expect("the park is there")
            .push(held);
        true
    }

    /// Hands on the events of park KEY in order, up to the first that needs a
    /// schema still missing (lib_x2cli's ParkDeliver).
    fn deliver(&mut self, c: &mut Client, key: (u32, u64)) {
        while let Some(first) = self.parks.get(&key).and_then(|p| p.first()).cloned() {
            if let Some(miss) = self.parked_miss(c, &first) {
                self.entries
                    .get_mut(&miss)
                    .expect("a missing schema has an entry")
                    .waiting
                    .push(key);
                return;
            }
            self.parks
                .get_mut(&key)
                .expect("the park is there")
                .remove(0);
            self.out.push(first);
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
                self.settle(c, rid, State::Known);
            }
            _ => self.settle(c, rid, State::Unknown),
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
        self.settle(c, id, if badid { State::Unknown } else { State::Known });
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
                        None => self.missed(c, id),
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
                    self.missed(c, id);
                }
            }
            Event::GwError(m) if self.ask_by.contains_key(&rid_key(m.request_id)) => {
                let id = self.ask_by[&rid_key(m.request_id)];
                self.missed(c, id);
            }
            Event::GwMsg(m) => self.gw_msg(c, ev, m.msg),
            Event::Records(m) => {
                let miss = self.miss(c, m.txnmsg);
                if !self.park(rid_key(m.request_id), Held::of(ev), miss) {
                    self.out.push(Held::of(ev));
                }
            }
            Event::FetchEnd(m) => {
                if !self.park(rid_key(m.request_id), Held::of(ev), None) {
                    self.out.push(Held::of(ev));
                }
            }
            Event::Gap(m) => {
                if !self.park(rid_key(m.request_id), Held::of(ev), None) {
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
            (_, Some(id), None) => self.missed(c, id),
            (Some(r), None, answer) => {
                let held = Held::of(ev);
                let miss = if answer.is_some() {
                    self.parked_miss(c, &held)
                } else {
                    None
                };
                if !self.park(rid_key(r), held.clone(), miss) {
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
