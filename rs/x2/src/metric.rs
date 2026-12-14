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
// Source: rs/x2/src/metric.rs
//

//! A process's [`lib_ams::MetricDb`], published through its gateway session.
//!
//! A process with no metrics ring of its own, one that is not a userproc, hands
//! its metrics to its gateway, which publishes them as its own under the
//! session's principal (the client metrics of txt/protocol/x2).  The app keeps
//! its metrics in a [`lib_ams::MetricDb`], as a process with a ring does, and
//! [`MetricSession`] is the [`lib_ams::MetricSink`] that carries what the
//! database publishes to the gateway: each definition as a UGDefMetricMsg, each
//! sample as a UGPubMetricMsg and each retirement as a UGUndefMetricMsg.  The
//! sink runs on any thread, the database's publisher; the frames go to the loop
//! through a [`crate::Feed`] and out on the session with [`Client::send`].
//!
//! A session's gateway forgets the metrics when the session ends, and the x2cli
//! library logs in again on a new one.  The sink's epoch is the count of logins,
//! so the database defines every metric again on each new login, and a message
//! handed over on one login and sent after the next is dropped, since the new
//! session holds none of the definitions it relies on.  The definition of metric
//! INDEX goes out under the request id [`crate::x2cli::METRIC_ID_BASE`] + INDEX,
//! so a refusal that the gateway answers reaches the app as `GwError` under an id
//! that [`crate::x2cli::metric_id_q`] tells, ends nothing, and is kept by
//! [`MetricLink::event`] for [`MetricSession::take_refused`].
//!
//! An app uses this or the x2cli library's own table
//! ([`Client::metric_def`]), not both: both count metric indexes from 0.

use std::collections::HashMap;
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::{Arc, Mutex};

use x2gen::Encode;
use x2gen::x2::{
    DefMetricMsg, MetricType, PubMetricMsg, UGDefMetricMsg, UGPubMetricMsg, UGUndefMetricMsg,
    UndefMetricMsg, Unit,
};

use crate::client::{Client, Event};
use crate::run::{Feed, Input};
use crate::x2cli::{METRIC_ID_BASE, MetricId, metric_id_q};

/// The longest client metric definition the sink hands over.  The gateway
/// refuses one its ring to the monitor cannot carry, and names it.
const MAX_MSG: usize = 4096;

/// What the sink and the app's handler share.
#[derive(Default)]
struct Shared {
    /// Logins so far, which is the sink's epoch.
    logins: AtomicU64,
    /// The session is logged in now.
    up: AtomicBool,
    /// The x2cli library ended for good.
    ended: AtomicBool,
    /// The names of the definitions sent, by metric index.
    names: Mutex<HashMap<u32, String>>,
    /// The definitions the gateway refused since the last take.
    refused: Mutex<Vec<String>>,
    /// The refusals told already, by metric index and text, so a definition the gateway
    /// refuses again on each login is told once.
    told: Mutex<std::collections::HashSet<(u32, String)>>,
}

/// One message for the loop to send, with the login it was made for.  A definition
/// is formatted on the loop, which knows the proc id its request ids carry.
struct Op {
    login: u64,
    what: What,
}

enum What {
    Def {
        index: u32,
        typ: MetricType,
        unit: Unit,
        name: Vec<u8>,
        label: Vec<u8>,
    },
    Frame(Vec<u8>),
}

/// The handler's end of a session's metrics: it learns the logins and the
/// refusals from the events ([`MetricLink::event`]).
#[derive(Clone)]
pub struct MetricLink {
    shared: Arc<Shared>,
}

/// A [`lib_ams::MetricSink`] that publishes through one session's gateway
/// ([`MetricLink::session`]).
pub struct MetricSession {
    shared: Arc<Shared>,
    feed: Feed<Op>,
}

impl MetricLink {
    /// Returns a link that has seen no event.
    pub fn new() -> MetricLink {
        MetricLink {
            shared: Arc::new(Shared::default()),
        }
    }

    /// Returns the input that carries the sink's frames onto the session, to
    /// register with [`crate::run`], and the sink, to give a
    /// [`lib_ams::MetricDb`] ([`lib_ams::MetricDb::set_sink`]).  The definitions go
    /// out under the request ids the run's client chooses
    /// ([`Client::metric_request_id`]).
    pub fn session<A: 'static>(&self) -> (Input<A>, MetricSession) {
        let shared = self.shared.clone();
        let (input, feed) = Input::queue(
            move |_app: &mut A, client: &mut Client, op: Op| {
                if shared.logins.load(Ordering::SeqCst) == op.login
                    && shared.up.load(Ordering::SeqCst)
                {
                    let frame = match &op.what {
                        What::Frame(frame) => frame.clone(),
                        What::Def {
                            index,
                            typ,
                            unit,
                            name,
                            label,
                        } => encode(&UGDefMetricMsg {
                            request_id: client.metric_request_id(MetricId(*index)),
                            metric_index: *index,
                            metric_type: *typ,
                            metric_unit: *unit,
                            metric_name: name,
                            label,
                        }),
                    };
                    let _ = client.send(&frame);
                }
            },
            |_app: &mut A, _client: &mut Client| {},
        );
        let session = MetricSession {
            shared: self.shared.clone(),
            feed,
        };
        (input, session)
    }

    /// Returns the definitions the gateway refused since the last call, each as
    /// `<name>: <the gateway's text>`.
    pub fn take_refused(&self) -> Vec<String> {
        std::mem::take(&mut *self.shared.refused.lock().unwrap())
    }

    /// Takes EV, an event the handler was handed: a login or a lost
    /// connection moves the session's epoch, the end of the client refuses every
    /// later write, and a refusal of a definition is kept for
    /// [`MetricSession::take_refused`].  Call it with every event.
    pub fn event(&self, ev: &Event<'_>) {
        match ev {
            Event::AuthOk { .. } => {
                self.shared.logins.fetch_add(1, Ordering::SeqCst);
                self.shared.up.store(true, Ordering::SeqCst);
            }
            Event::Disconnected { .. } => {
                self.shared.up.store(false, Ordering::SeqCst);
            }
            Event::Ended(_) => {
                self.shared.up.store(false, Ordering::SeqCst);
                self.shared.ended.store(true, Ordering::SeqCst);
            }
            Event::GwError(e) if metric_id_q(e.request_id) => {
                let index = (e.request_id.value - METRIC_ID_BASE) as u32;
                let name = self.shared.names.lock().unwrap().get(&index).cloned();
                let text = String::from_utf8_lossy(e.text).into_owned();
                if self
                    .shared
                    .told
                    .lock()
                    .unwrap()
                    .insert((index, text.clone()))
                {
                    self.shared.refused.lock().unwrap().push(format!(
                        "{}: {}",
                        name.unwrap_or_else(|| index.to_string()),
                        text
                    ));
                }
            }
            _ => {}
        }
    }
}

impl Default for MetricLink {
    fn default() -> MetricLink {
        MetricLink::new()
    }
}

impl MetricSession {
    /// Returns true when the x2cli library has ended for good, and every write
    /// is refused.
    pub fn ended(&self) -> bool {
        self.shared.ended.load(Ordering::SeqCst)
    }

    /// Returns the definitions the gateway refused since the last call, each as
    /// `<name>: <the gateway's text>`.
    pub fn take_refused(&self) -> Vec<String> {
        std::mem::take(&mut *self.shared.refused.lock().unwrap())
    }

    /// Hands FRAME to the loop when the session is logged in, and returns false
    /// otherwise.  The loop drops it when a login came in between.
    fn send(&self, what: What) -> bool {
        let up = self.shared.up.load(Ordering::SeqCst) && !self.ended();
        up && self.feed.send(Op {
            login: self.shared.logins.load(Ordering::SeqCst),
            what,
        })
    }
}

/// Returns the wire form of MSG.
fn encode<M: Encode>(msg: &M) -> Vec<u8> {
    let mut buf = Vec::with_capacity(msg.size());
    msg.encode_into(&mut buf);
    buf
}

impl lib_ams::MetricSink for MetricSession {
    fn max_msg(&self) -> usize {
        MAX_MSG
    }

    fn def(&mut self, msg: &DefMetricMsg) -> bool {
        let index = msg.metric_id.index;
        let sent = self.send(What::Def {
            index,
            typ: msg.metric_type,
            unit: msg.metric_unit,
            name: msg.metric_name.to_vec(),
            label: msg.label.to_vec(),
        });
        if sent {
            self.shared
                .names
                .lock()
                .unwrap()
                .insert(index, String::from_utf8_lossy(msg.metric_name).into_owned());
        }
        sent
    }

    fn sample(&mut self, msg: &PubMetricMsg) -> bool {
        self.send(What::Frame(encode(&UGPubMetricMsg {
            metric_index: msg.id.index,
            vlast: msg.vlast,
            n: msg.n,
        })))
    }

    fn undef(&mut self, msg: &UndefMetricMsg) -> bool {
        let sent = self.send(What::Frame(encode(&UGUndefMetricMsg {
            metric_index: msg.metric_id.index,
        })));
        if sent {
            let index = msg.metric_id.index;
            self.shared.names.lock().unwrap().remove(&index);
            self.shared
                .told
                .lock()
                .unwrap()
                .retain(|(i, _)| *i != index);
        }
        sent
    }

    fn epoch(&self) -> u64 {
        self.shared.logins.load(Ordering::SeqCst)
    }
}
