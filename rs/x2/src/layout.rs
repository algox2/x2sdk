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
// Source: rs/x2/src/layout.rs
//

//! LayoutStore stores the openacr layouts of an app's messages on /sys/schema
//! and registers each with the cluster, as x2write -payload:layout does.  The
//! office gives a layout a type number only once /sys/schema holds it, so the
//! store waits for its records to commit at the cluster's acklevel before it
//! registers them.  Writing /sys/schema takes an operator's grant, and the
//! office gives any principal the number of a layout that /sys/schema holds,
//! so a store that the gateway refuses the write registers its layouts at once,
//! and gets the number of each one an operator stored.  The app then hears
//! `Appmsg` for each layout, and publishes its messages once the layout has its
//! number.

use x2gen::Encode;
use x2gen::x2::{
    FetchFlags, KeyedMsg, Openmode, RequestId, SchemaMsg, Schemakind, StreamId, UASyncEndMsg,
};

use crate::client::{Client, Event};
use crate::schema::Held;

/// Stores layouts on /sys/schema and registers them.  Hand it every event of
/// the client ([`LayoutStore::handle`]) ahead of the app, and act on the events
/// it returns.  Its open of /sys/schema and its fetch of the stream's last
/// record take their request ids from the client's request_id().
#[derive(Debug, Default)]
pub struct LayoutStore {
    texts: Vec<String>,
    records: Vec<u8>,
    open: Option<RequestId>,
    fetch: Option<RequestId>,
    /// The stream the open answered, in either role.
    sid: Option<StreamId>,
    /// Whether the open answered in the write role.
    write: bool,
    /// The cluster's acklevel, from the login.
    acklevel: u8,
    /// Whether the last fetch delivered the record it reads.
    delivered: bool,
    registered: bool,
}

impl LayoutStore {
    /// Returns a store of the layouts TEXTS, each the canonical text of an
    /// openacr layout, such as the OPENACR constant of a message of the codec,
    /// or an error when a text's first row is no gendb.msg row.
    pub fn new(texts: &[&str]) -> Result<LayoutStore, String> {
        let mut records = Vec::new();
        for t in texts {
            let msg = lib_x2prot::read_msg(lib_x2prot::get_openacr_first_row(t))
                .ok_or("a layout's first row is no gendb.msg row")?;
            let mut schema = Vec::new();
            SchemaMsg {
                kind: Schemakind::openacr,
                name: msg.ctype.as_bytes(),
                text: t.as_bytes(),
            }
            .encode_into(&mut schema);
            let id = lib_x2prot::get_schema_id(
                Schemakind::openacr.value,
                msg.ctype.as_bytes(),
                t.as_bytes(),
            );
            let key = lib_x2prot::schema_id_text(&id);
            KeyedMsg {
                expires: Default::default(),
                flags: Default::default(),
                key: key.as_bytes(),
                payload: &schema,
            }
            .encode_into(&mut records);
        }
        Ok(LayoutStore {
            texts: texts.iter().map(|t| t.to_string()).collect(),
            records,
            ..LayoutStore::default()
        })
    }

    /// Registers every layout once and lets /sys/schema go.
    fn register(&mut self, c: &mut Client) {
        self.registered = true;
        for t in &self.texts {
            let _ = c.appmsg_register(t.as_bytes());
        }
        if let Some(id) = self.open {
            let _ = c.close_open(id);
        }
    }

    /// Takes event EV of client C, and returns the events the app acts on.  The
    /// store's own events -- the open of /sys/schema, its refusal, its sync,
    /// the records and end of its fetch, and its close -- return none.  The
    /// first login opens /sys/schema in lane mode, which takes an operator's
    /// grant.  An open that ends with no answer in the write role, a refused
    /// one among them, registers every layout at once and publishes none, so
    /// the office gives a number to each layout an operator stored.  Each write
    /// answer of the open publishes every layout from the eof it gives, and
    /// syncs.  A sync answer says only that the records are sequenced, and the
    /// office reads a layout through a key query that finds committed records.
    /// So the sync answer with eof E fetches [E-1, E) at the cluster's
    /// acklevel, which delivers the record at E-1 once it commits at that
    /// level.  The fetch's end with retcode 0, after that record came,
    /// registers every layout once, and the store lets /sys/schema go.  A
    /// fetch that ends otherwise registers nothing, and a sync that does not
    /// answer registers nothing.  Both wait for the reopen the x2cli library
    /// makes, which publishes, syncs and fetches again.
    pub fn handle(&mut self, c: &mut Client, ev: &Event<'_>) -> Vec<Held> {
        let mine = |id: RequestId| self.open == Some(id);
        let fetch = |id: RequestId| self.fetch == Some(id);
        let stream = |id: StreamId| self.sid == Some(id);
        match ev {
            Event::AuthOk { msg, .. } => {
                self.acklevel = msg.acklevel;
                if self.open.is_none() {
                    let id = c.request_id();
                    self.open = Some(id);
                    self.fetch = Some(c.request_id());
                    let _ = c.open(id, b"/sys/schema", Openmode::lane, 0);
                }
                vec![Held::of(ev)]
            }
            Event::Opened(m) if mine(m.request_id) => {
                self.sid = Some(m.stream_id);
                self.write |= m.write;
                if m.write && !self.registered {
                    let _ = c.publish(m.stream_id, m.eof, &self.records);
                    let _ = c.sync(m.stream_id);
                }
                Vec::new()
            }
            Event::GwError(m) if mine(m.request_id) || fetch(m.request_id) => Vec::new(),
            Event::OpenEnd(m) if mine(m.request_id) => {
                if !self.write && !self.registered {
                    self.register(c);
                }
                Vec::new()
            }
            Event::WriteEnd(m) if mine(m.request_id) => Vec::new(),
            Event::SyncEnd(m) if stream(m.stream_id) => {
                if m.why == UASyncEndMsg::why_answered && !self.registered {
                    if m.eof == 0 {
                        self.register(c);
                    } else if let Some(id) = self.fetch {
                        let mut flags = FetchFlags::default();
                        flags.set_acklevel(self.acklevel);
                        if c.fetch(id, m.stream_id, m.eof - 1, m.eof, flags).is_ok() {
                            self.delivered = false;
                        }
                    }
                }
                Vec::new()
            }
            Event::Records(m) if fetch(m.request_id) => {
                self.delivered = true;
                Vec::new()
            }
            Event::Gap(m) if fetch(m.request_id) => Vec::new(),
            Event::FetchEnd(m) if fetch(m.request_id) => {
                if m.retcode == 0 && self.delivered && !self.registered {
                    self.register(c);
                }
                Vec::new()
            }
            Event::Closed(m) if stream(m.stream_id) => Vec::new(),
            Event::Rejected(m) if stream(m.stream_id) => Vec::new(),
            _ => vec![Held::of(ev)],
        }
    }
}
