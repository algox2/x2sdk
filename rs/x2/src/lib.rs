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
// Source: rs/x2/src/lib.rs
//

//! A native client of the X2 gateway.  It speaks the client protocol whose
//! codecs amc generates into the x2gen crate: it opens streams, publishes
//! records, syncs, and reads a range of a stream or follows its tail.  The
//! default build uses std alone; the `tokio` feature adds [`tokio::run`].
//!
//! A connection runs over TCP to a gateway's x2 port, or, when the process is a
//! native-api userproc, over the shm pair x2sup names in the `-proc:` argument
//! it appends; [`proc_arg`] finds that argument, and [`Options::proc`] takes
//! it.
//!
//! # Two layers
//!
//! The client is the x2cli library and a loop.  The x2cli library
//! ([`x2cli::X2cli`]) holds every rule of the protocol, and no socket, clock or
//! thread: it takes calls and produces frames for the gateway, orders to dial
//! and hang up, and events for the app.  The loop, [`run`], owns the
//! connection and the clock, and runs the app beside the x2cli library.
//!
//! The loop is a standard event loop.  One thread waits for the next input,
//! the gateway's bytes, the timer or an input the app registered, and handles
//! it to completion before it takes the next.  Handling an input means calling
//! the x2cli library with it, or the app's function for it, and then calling
//! the app's [`Handler`] once per event the x2cli library produced, in order.
//! A handler makes requests through the [`Client`] it is handed, and each
//! request returns at once, with the [`Refusal`] when the x2cli library refuses
//! it.  So the app and the x2cli library act in one order: a request the app
//! makes after an event reaches the x2cli library after that event.  A refusal
//! is the generated x2.Refusal, and an app compares its `why` with the
//! generated constants, such as `Refusal::why_no_room`.
//!
//! A handler runs to completion and never blocks.  While it runs the loop
//! reads nothing and sends no heartbeat.  Work that has to wait runs on a
//! thread of the app's, which hands its result to the loop through a [`Feed`].
//! Other threads only move bytes: a dial thread connects, a reader and a writer
//! thread move the connection's bytes, and a line thread reads an
//! [`Input::lines`] reader.
//!
//! # Example
//!
//! ```no_run
//! use x2gen::x2::{FetchFlags, Openmode, RequestId, StreamId};
//! use x2::{Client, Event, Handler, Options};
//!
//! /// Publishes one record on /public/anon, and reads it back.
//! #[derive(Default)]
//! struct Hello {
//!     open: RequestId,
//!     fetch: RequestId,
//!     sid: StreamId,
//! }
//!
//! impl Handler for Hello {
//!     fn event(&mut self, c: &mut Client, ev: Event<'_>) {
//!         match ev {
//!             Event::AuthOk { .. } if self.open.value == 0 => {
//!                 self.open = c.request_id();
//!                 let _ = c.open(self.open, "/public/anon", Openmode::lane, 0);
//!             }
//!             Event::Opened(m) if m.request_id == self.open && !m.reopen => {
//!                 self.sid = m.stream_id;
//!                 let _ = c.publish(m.stream_id, m.eof, &x2::raw_record(b"hello"));
//!                 self.fetch = c.request_id();
//!                 let mut flags = FetchFlags::default();
//!                 flags.set_acklevel(1);
//!                 let _ = c.fetch(self.fetch, m.stream_id, m.eof, m.eof + 1, flags);
//!             }
//!             Event::Records(r) => {
//!                 for rec in x2::messages(&r, self.sid) {
//!                     println!("{} {}", rec.seq, String::from_utf8_lossy(rec.data));
//!                 }
//!             }
//!             Event::FetchEnd(m) if m.request_id == self.fetch => {
//!                 let _ = c.leave();
//!             }
//!             _ => {}
//!         }
//!     }
//! }
//!
//! x2::run(&Options::new("127.0.0.1:8850"), &mut Hello::default(), vec![]).unwrap();
//! ```
//!
//! # Reconnect
//!
//! The x2cli library dials a lost connection again, logs in again and opens
//! again every stream the app holds, and `Opened` comes again with `reopen`
//! set.  The dials before the first login spend the same retry budget as the
//! dials of a later outage.  A fetch carries on from the record after the last
//! one it delivered.  A writer is the producer's: the client keeps no copy of a
//! record once written, and the producer publishes from the eof of the
//! reopen's `Opened`.

mod admin;
mod ckpt;
mod client;
mod layout;
mod link;
mod metric;
mod record;
mod run;
mod schema;
pub mod signal;

mod streamid;
#[cfg(feature = "tokio")]
pub mod tokio;
pub mod x2cli;

use std::fmt;
use std::io;
use std::net::TcpStream;
use std::sync::Arc;
use std::time::Duration;

use x2gen::Encode;
use x2gen::ams::ProcId;
use x2gen::x2::{RawMsg, Reason};

pub use admin::{Admin, AdminEnd, AdminError, AdminFail};
pub use ckpt::{Ckpt, CkptApp, CkptCx, CkptError, CkptStop};
pub use client::{Client, Event, Handler};
pub use layout::LayoutStore;
pub use lib_ams::{ProcSpec, args, parse_proc_spec, proc_arg};
pub use metric::{MetricLink, MetricSession};
pub use record::{Rec, messages};
use run::Failure;
pub use run::{Feed, Input, run};
pub use schema::{Held, Schema, fieldval_text};
pub use streamid::SEQ_NONE;
pub use x2cli::Refusal;

/// The end of a fetch that follows the live tail and never ends.
pub const TAIL: u64 = u64::MAX;

/// Returns DATA as one x2.RawMsg record frame, the record a producer of plain
/// bytes publishes.
pub fn raw_record(data: &[u8]) -> Vec<u8> {
    let mut ret = Vec::new();
    RawMsg { data }.encode_into(&mut ret);
    ret
}

/// A dial in place of the TCP connect, for tests: it takes a gateway's address
/// and returns the connected socket, or the failure the dial reports.
pub type Dialer = Arc<dyn Fn(&str) -> io::Result<TcpStream> + Send + Sync>;

/// How the loop connects, and what the x2cli library is configured with.
#[derive(Clone)]
pub struct Options {
    /// The gateways' x2 ports, host:port, dialed in turn from the first.
    pub gw: Vec<String>,
    /// A bearer token `<id>.<secret>`; None logs in with no credentials.
    pub token: Option<String>,
    /// The cluster a gateway must announce in its connect answer before the
    /// token goes out; a gateway that announces another ends the run
    /// (Unauthorized, with `Error::Ended`'s mismatch).  Empty checks none.
    pub env: String,
    /// Ask for heartbeats: the x2cli library beats once a second and drops a
    /// connection silent for 10.
    pub hb: bool,
    /// The gateway's idle drop to ask for, in seconds; 0 keeps the gateway's.
    pub hbtimeout: u32,
    /// Ask for pubcredit: a publish that does not fit is refused, why 4, and
    /// `PubRoom` says when to go on.
    pub pubcredit: bool,
    /// Passes over the gateways per outage before the x2cli library ends, the
    /// dials before the first login being an outage too; 0 dials each gateway
    /// once.
    pub conn_max_retry: u32,
    /// The least time between two dials of one gateway; zero dials at once.
    pub conn_backoff: Duration,
    /// The time a dial has to connect; None waits as long as the system does.
    pub conn_timeout: Option<Duration>,
    /// The filesystem id the cluster must name; zero takes the first one a
    /// gateway names.
    pub fsid: [u8; 16],
    /// The proc id of the client's request ids, never zero; None takes
    /// x2write's.
    pub proc_id: Option<ProcId>,
    /// The text after `-proc:` when the process runs as a native-api userproc:
    /// the loop then speaks over the shm pair it names, with the proc id x2sup
    /// pinned, and GW and TOKEN are not used.
    pub proc: Option<String>,
    /// A dial in place of the TCP connect, for tests.
    pub dialer: Option<Dialer>,
}

impl Options {
    /// Returns the options that dial GW, a comma-separated list of the
    /// gateways' x2 ports, with heartbeats, pubcredit, five passes per outage
    /// and a backoff of 200 ms.
    pub fn new(gw: &str) -> Options {
        Options {
            gw: gw.split(',').map(str::to_string).collect(),
            ..Options::default()
        }
    }
}

impl Default for Options {
    fn default() -> Options {
        Options {
            gw: Vec::new(),
            token: None,
            env: String::new(),
            hb: true,
            hbtimeout: 0,
            pubcredit: true,
            conn_max_retry: 5,
            conn_backoff: Duration::from_millis(200),
            conn_timeout: None,
            fsid: [0; 16],
            proc_id: None,
            proc: None,
            dialer: None,
        }
    }
}

impl fmt::Debug for Options {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("Options")
            .field("gw", &self.gw)
            .field("token", &self.token.as_ref().map(|_| "..."))
            .field("env", &self.env)
            .field("hb", &self.hb)
            .field("hbtimeout", &self.hbtimeout)
            .field("pubcredit", &self.pubcredit)
            .field("conn_max_retry", &self.conn_max_retry)
            .field("conn_backoff", &self.conn_backoff)
            .field("conn_timeout", &self.conn_timeout)
            .field("fsid", &self.fsid)
            .field("proc_id", &self.proc_id)
            .field("proc", &self.proc)
            .field("dialer", &self.dialer.as_ref().map(|_| "..."))
            .finish()
    }
}

/// Why a run ended without the app leaving.
#[derive(Debug)]
pub enum Error {
    /// The run could not start: the options name no gateway, a `-proc:` spec
    /// is bad, or the system refused a thread.
    Io(io::Error),
    /// The x2cli library ended for REASON, an x2.Reason other than Success,
    /// which TEXT says in words.  When it ended for Gateway_unreachable after
    /// a failed dial, GW is that dial's gateway, host:port, and TEXT its error
    /// as lib_x2cli prints it.
    Ended {
        reason: Reason,
        text: String,
        gw: Option<String>,
        /// The intended cluster and the one a gateway announced, when the
        /// run ended because they differ.
        mismatch: Option<(String, String)>,
    },
    /// The app ended the run with [`Client::fail`].
    App(Box<dyn std::error::Error + Send + Sync>),
}

impl Error {
    /// Returns the error of an end for REASON, after FAILURE, the loop's last
    /// failed dial or connection, and MISMATCH, the intended cluster and the
    /// one a gateway announced when they differ.
    pub(crate) fn ended(
        reason: Reason,
        failure: Option<Failure>,
        mismatch: Option<(String, String)>,
    ) -> Error {
        let mut gw = None;
        let text = match (reason, failure) {
            (Reason::Gateway_unreachable, Some(f)) if !f.error.is_empty() => {
                gw = f.dial.then_some(f.addr);
                f.error
            }
            (Reason::Gateway_unreachable, _) => "no gateway answered the dials".into(),
            (Reason::Unauthorized, _) => "authentication refused".into(),
            (Reason::Bad_signature, _) => {
                "the gateway refuses this client's protocol version or signature".into()
            }
            (Reason::Bad_filesystem, _) => "the gateway names another filesystem".into(),
            (Reason::Protocol_error, _) => {
                "the gateway sent a frame the client cannot accept".into()
            }
            (other, _) => format!("the x2cli library ended, reason {}", other.value),
        };
        Error::Ended {
            reason,
            text,
            gw,
            mismatch,
        }
    }
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Error::Io(e) => write!(f, "x2: {e}"),
            Error::Ended { text, .. } => write!(f, "x2: {text}"),
            Error::App(e) => write!(f, "{e}"),
        }
    }
}

impl std::error::Error for Error {
    fn source(&self) -> Option<&(dyn std::error::Error + 'static)> {
        match self {
            Error::Io(e) => Some(e),
            Error::App(e) => Some(e.as_ref()),
            Error::Ended { .. } => None,
        }
    }
}
