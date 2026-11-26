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
// Source: rs/x2/src/bin/rsx2bench.rs
//

//! rsx2bench is the x2bench worker on the Rust client, which a flow with
//! `impl:rs` runs.  It speaks the C++ worker's protocol on the command stream
//! (cpp/x2bench/worker.cpp), which txt/rule/x2bench.md describes under "The
//! worker protocol and its impls", and each function names the C++ one it
//! stands for.
//!
//! ```text
//! rsx2bench -wname:<x2bench-R-N> [-cmd_stream:PATH] [-gw:<gateways>] [-datagw:<gateway>]
//!           [-attach:sock|shm] [-pubcredit:Y|N] [-ack] [-acklevel:N] [-netproto:x2]
//! ```

#[allow(dead_code)]
mod x2tool;

use std::collections::{HashMap, VecDeque};
use std::io;
use std::process::ExitCode;
use std::sync::LazyLock;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

use algo_lib::{Tuple, double, keyval, untime};
use lib_ams::Lathist;
use x2::{Client, Event, Feed, Handler, Input};
use x2gen::Encode;
use x2gen::algo::UnTime;
use x2gen::ams::Proctype;
use x2gen::x2::{
    FetchFlags, Openmode, Reason, Refusal, RequestId, StreamId, TrafMsg, Traftime, Txnmsg,
    UAWriteEndMsg,
};

/// The bytes the client may hold for the gateway before the writers wait, as the
/// C++ worker's OutFullQ.
const OUT_ROOM: usize = 4 << 20;
/// The longest command-stream line, a quarter of the default maxpayload, as the
/// C++ BusLineAdd.
const LINE_MAX: usize = 16384;
/// The messages one writer sends per visit when the open names no run.
const RUN_DEFAULT: u32 = 100;
/// The debt a paced schedule may carry.
const PACE_DEBT: f64 = 0.010;
/// What a writer waits for, the index of its wait in Batch::wait.
const WAIT_CREDIT: usize = 0;
const WAIT_OUT: usize = 1;

/// The instant the worker's clock counts from.
static EPOCH: LazyLock<Instant> = LazyLock::new(Instant::now);

/// A traffic shape, as atfdb.benchprofile names it.
#[derive(Clone, Copy, Default, PartialEq)]
enum Shape {
    #[default]
    Steady,
    Poisson,
    Onoff,
    Opra,
}

/// A pace as the open names it, the phase of its shape, the deadline of its
/// next message, and the state of its draws.  Times are seconds on the worker's
/// clock (now).  A pace whose rate is 0 holds nothing back.
#[derive(Clone, Copy, Default)]
struct Pace {
    rate: f64,
    shape: Shape,
    period: f64,
    duty: f64,
    quiet: f64,
    decay: f64,
    peak: f64,
    bursting: bool,
    burst_beg: f64,
    phase_beg: f64,
    phase_end: f64,
    next: f64,
    rng: u64,
}

impl Pace {
    /// Starts the shape's cycle and the schedule at NOW (RestartPace).
    fn restart(&mut self, now: f64) {
        self.bursting = false;
        self.phase_beg = now;
        self.phase_end = now;
        self.next = now;
    }

    /// Returns a uniform draw in (0, 1].
    fn random(&mut self) -> f64 {
        self.rng ^= self.rng << 13;
        self.rng ^= self.rng >> 7;
        self.rng ^= self.rng << 17;
        ((self.rng >> 11) as f64 + 1.0) / ((1u64 << 53) as f64)
    }

    /// Returns how far NOW sits into the onoff period.
    fn phase(&self, now: f64) -> f64 {
        if self.period > 0.0 {
            (now - self.phase_beg) % self.period
        } else {
            0.0
        }
    }

    /// Returns the seconds until the pace next allows a message, drawn at NOW
    /// (NextInterval).
    fn interval(&mut self, now: f64) -> f64 {
        let quiet_rate = self.quiet * self.rate;
        let mut secs = 1.0 / self.rate.max(1e-9);
        if self.shape == Shape::Poisson {
            secs = -self.random().ln() / self.rate.max(1e-9);
        } else if self.shape == Shape::Onoff {
            let phase = self.phase(now);
            secs = if phase < self.duty * self.period {
                1.0 / self.peak.max(1e-9)
            } else if quiet_rate > 0.0 {
                1.0 / quiet_rate
            } else {
                (self.period - phase).max(1e-9)
            };
        } else if self.shape == Shape::Opra {
            if now >= self.phase_end {
                self.bursting = !self.bursting;
                if self.bursting {
                    let dur = (self.period * self.duty).max(1e-6) * (0.5 + self.random());
                    self.burst_beg = now;
                    self.phase_end = now + dur;
                } else {
                    let gap = (self.period * (1.0 - self.duty)).max(1e-6);
                    self.phase_end = now - self.random().ln() * gap;
                }
            }
            let span = self.phase_end - self.burst_beg;
            let progress = if span > 0.0 {
                ((now - self.burst_beg) / span).min(1.0)
            } else {
                1.0
            };
            secs = if self.bursting {
                1.0 / (self.peak * (1.0 - (1.0 - self.decay) * progress)).max(1e-9)
            } else if quiet_rate > 0.0 {
                1.0 / quiet_rate
            } else {
                (self.phase_end - now).max(1e-9)
            };
        }
        secs
    }

    /// Returns whether NOW sits in a phase whose quiet floor is zero, which
    /// promises silence (PaceSilentQ).
    fn silent(&self, now: f64) -> bool {
        let floor0 = self.rate > 0.0 && self.quiet * self.rate <= 0.0;
        match self.shape {
            Shape::Onoff => floor0 && self.phase(now) >= self.duty * self.period,
            Shape::Opra => floor0 && !self.bursting && now < self.phase_end,
            _ => false,
        }
    }

    /// Returns whether the pace holds the next message past NOW (PaceFullQ).
    fn ahead(&self, now: f64) -> bool {
        self.rate > 0.0 && self.next > now
    }

    /// Moves the deadline past the message just released: from the last
    /// deadline, so the wake latency never adds to the interval, or from NOW
    /// past a debt of PACE_DEBT (PaceNextDeadline).
    fn advance(&mut self, now: f64) {
        let base = if self.next + PACE_DEBT < now {
            now
        } else {
            self.next
        };
        self.next = base + self.interval(now);
    }

    /// Forfeits the message a passed deadline owed while NOW sits in a silent
    /// phase, and moves the deadline to the phase's end (PaceForfeitSilent).
    fn forfeit(&mut self, now: f64) {
        if self.next <= now && self.silent(now) {
            self.next = now + self.interval(now);
        }
    }
}

/// One stream of the current open, and what it moves in the current batch.
#[derive(Default)]
struct Traf {
    name: String,
    /// The stream is written; else it is read.
    write: bool,
    open: RequestId,
    sid: StreamId,
    /// The eof the open answered with, None until it answers.
    eof: Option<u64>,
    /// A writer's next seq, or where a follow reader's next batch begins.
    seq: u64,
    /// The messages a writer sent since the open, its TrafMsg.seq_x2traf.
    nseq: u64,
    pace: Pace,
    /// The batch: the messages to move, those released so far (all at the
    /// begin, one per read of a relay, or one per deadline of a paced
    /// reader), those moved and their bytes, and a reader's first seq.  A
    /// live read is timed.
    max: u64,
    rel: u64,
    tot: u64,
    bytes: u64,
    beg: u64,
    live: bool,
    /// A reader's read in flight.
    fetch: Option<RequestId>,
    /// A writer's wait: since when, and for what (WAIT_CREDIT, WAIT_OUT).
    block: Option<(f64, usize)>,
}

/// The batch, open from its begin to its report.
#[derive(Default)]
struct Batch {
    open: bool,
    no: u32,
    tbeg: Option<SystemTime>,
    nsync: u32,
    ack_pending: u64,
    n_ack: u64,
    n_ack_lost: u64,
    n_reject: u32,
    reason: Option<Reason>,
    lat_nneg: u64,
    /// The seconds the writers waited, for pubcredit and for out-buffer room.
    wait: [f64; 2],
}

/// The worker's state.
#[derive(Default)]
struct Worker {
    wname: String,
    cmd_stream: String,
    attach: String,
    ack: bool,
    acklevel: u8,
    /// The gateway the connection reached, for the report.
    gw: String,
    /// The command stream: its open, its handle and its read, and the leading
    /// chunks of a directive, joined at its last.
    bus_open: Option<RequestId>,
    bus_sid: StreamId,
    bus_fetch: Option<RequestId>,
    /// The bus lines the client refused, in order, which a later tick sends.
    bus_held: VecDeque<String>,
    part: String,
    /// The open: its generation, its payload record, its streams, the readers
    /// by their read in flight, and a relay's outputs with the next one a read
    /// releases a write onto.
    open_gen: String,
    msg_size: u64,
    /// The messages a writer sends to one stream per visit, from the open.
    run: u32,
    record: Vec<u8>,
    trafs: Vec<Traf>,
    by_fetch: HashMap<u64, usize>,
    echo: bool,
    outputs: Vec<usize>,
    rr: usize,
    batch: Batch,
    lat: Lathist,
    /// A begin held until its instant.
    held: Option<(f64, Tuple)>,
    next_status: f64,
    fatal: bool,
    pump: Option<Feed<()>>,
    pump_pending: bool,
    buf: Vec<u8>,
}

/// Returns the seconds since the worker started, the clock its paces run on.
fn now() -> f64 {
    EPOCH.elapsed().as_secs_f64()
}

/// Returns T in nanoseconds since the epoch.
fn nanos(t: SystemTime) -> i64 {
    t.duration_since(UNIX_EPOCH)
        .map_or(0, |d| d.as_nanos() as i64)
}

impl Worker {
    /// Publishes LINE on the command stream, as one acked record the gateway
    /// numbers.  A line before the stream opened is dropped.  A line the
    /// client refuses waits, with the lines after it, until a tick finds the
    /// stream taking them (bus_flush).  So a report or fatal line made while
    /// the connection is lost reaches the orchestrator after the reconnect,
    /// as a pyx2 publish waits for its stream to open.
    fn bus(&mut self, c: &mut Client, line: &str) {
        if self.bus_sid != StreamId::default() {
            self.bus_held.push_back(line.to_string());
            self.bus_flush(c);
        }
    }

    /// Sends the held bus lines in order, up to the first that the client
    /// refuses.
    fn bus_flush(&mut self, c: &mut Client) {
        let mut sent = true;
        while sent && !self.bus_held.is_empty() {
            let id = c.request_id();
            let line = &self.bus_held[0];
            sent = c
                .publish_ack(id, self.bus_sid, &x2::raw_record(line.as_bytes()))
                .is_ok();
            if sent {
                self.bus_held.pop_front();
            }
        }
    }

    /// Adds FRAG to LINE, which begins with HEAD; a LINE that would grow past
    /// LINE_MAX goes out first marked more:Y (BusLineAdd).
    fn bus_add(&mut self, c: &mut Client, line: &mut String, head: &str, frag: &str) {
        if line.len() > head.len() && line.len() + frag.len() > LINE_MAX {
            let full = format!("{line}{}", keyval("more", "Y"));
            self.bus(c, &full);
            *line = head.to_string();
        }
        line.push_str(frag);
    }

    /// Feeds the pump a pass of the writers, unless one is pending.  The gate
    /// holds the pass while the connection has no room.
    fn kick(&mut self) {
        if let (false, Some(f)) = (self.pump_pending, &self.pump) {
            self.pump_pending = f.send(());
        }
    }

    /// Publishes one message of writer I: a TrafMsg stamped with its send time,
    /// holding the record of the current payload, and advances its pace from
    /// NOW (PubOne).  Returns the wait of a publish the writer has to hold: one
    /// pubcredit had no room for (WAIT_CREDIT), and one refused while the
    /// stream is not open on a logged-in connection (WAIT_OUT), which the
    /// C++ worker holds while its stream has no connection.  The reopen sends
    /// the held publish.  Any other refusal counts as a publish made, as the
    /// C++ worker counts one, so the writer still ends its batch.
    fn pub_one(&mut self, c: &mut Client, i: usize, now: f64) -> Option<usize> {
        let src = c.proc_id();
        let t = &mut self.trafs[i];
        let msg = TrafMsg {
            stream_id: t.sid,
            src,
            seq_x2traf: t.nseq,
            bytes_total: t.bytes + self.msg_size,
            timestamps: Traftime {
                x2traf: UnTime {
                    value: nanos(SystemTime::now()),
                },
                ..Default::default()
            },
            payload: &self.record,
        };
        self.buf.clear();
        msg.encode_into(&mut self.buf);
        let ret = if self.ack {
            let id = c.request_id();
            c.publish_ack(id, t.sid, &self.buf)
        } else {
            c.publish(t.sid, t.seq, &self.buf)
        };
        let wait = match ret {
            Err(r) if r.why == Refusal::why_no_room => Some(WAIT_CREDIT),
            Err(r) if r.why == Refusal::why_not_open => Some(WAIT_OUT),
            _ => None,
        };
        if wait.is_none() {
            if ret.is_ok() && self.ack {
                self.batch.ack_pending += 1;
            } else if ret.is_ok() {
                t.seq += 1;
            }
            t.nseq += 1;
            t.tot += 1;
            t.bytes += self.msg_size;
            if t.pace.rate > 0.0 {
                t.pace.advance(now);
            }
        }
        wait
    }

    /// Takes one pass of the writers (WorkerOutflow).  A writer with a released
    /// message sends up to a run of them while its pace and the connection
    /// allow, then waits for pubcredit, out-buffer room or its stream's
    /// reopen, and syncs once it
    /// sent its count, unless acks confirm each publish.  The pass feeds the
    /// next one while a writer may send now.  The gate holds that pass while
    /// the connection is full, and PubRoom, the tick, a relay's read and a
    /// reopen each feed one.
    fn pump(&mut self, c: &mut Client) {
        self.pump_pending = false;
        let now = now();
        let mut more = false;
        for i in 0..self.trafs.len() {
            let t = &mut self.trafs[i];
            if !t.write || t.tot >= t.rel {
                continue;
            }
            if c.queued() >= OUT_ROOM {
                t.block.get_or_insert((now, WAIT_OUT));
                more = true;
                continue;
            }
            if let Some((beg, why)) = t.block.take() {
                self.batch.wait[why] += now - beg;
            }
            t.pace.forfeit(now);
            let mut wait = None;
            for _ in 0..self.run {
                let t = &self.trafs[i];
                if wait.is_some() || t.tot >= t.rel || t.pace.ahead(now) || c.queued() >= OUT_ROOM {
                    break;
                }
                wait = self.pub_one(c, i, now);
            }
            let t = &mut self.trafs[i];
            if let Some(why) = wait {
                t.block = Some((now, why));
            }
            if t.tot >= t.max && !self.ack && c.sync(t.sid).is_ok() {
                self.batch.nsync += 1;
            }
            more |= wait.is_none() && t.tot < t.rel && !t.pace.ahead(now);
        }
        if more {
            self.kick();
        }
        self.maybe_report(c);
    }

    /// Reads what reader I's batch released and it has not read (FetchTraf),
    /// after a paced reader releases one message per deadline its pace passed
    /// (FetchPaced).  A stream carries one read, so a read in flight holds the
    /// next until its end.
    fn read(&mut self, c: &mut Client, i: usize) {
        let now = now();
        let t = &mut self.trafs[i];
        if t.fetch.is_none() {
            if t.pace.rate > 0.0 && t.tot >= t.rel {
                t.pace.forfeit(now);
                while t.rel < t.max && !t.pace.ahead(now) {
                    t.pace.advance(now);
                    t.rel += 1;
                }
            }
            if t.tot < t.rel {
                let id = c.request_id();
                let mut flags = FetchFlags::default();
                flags.set_acklevel(self.acklevel);
                if c.fetch(id, t.sid, t.beg + t.tot, t.beg + t.rel, flags)
                    .is_ok()
                {
                    t.fetch = Some(id);
                    self.by_fetch.insert(id.value, i);
                }
            }
        }
    }

    /// Counts one message of BYTES bytes that reader I read, and releases one
    /// write of a relay onto its outputs in turn (CountSubMsg).
    fn count(&mut self, i: usize, bytes: u64) {
        let t = &mut self.trafs[i];
        t.tot += 1;
        t.bytes += bytes;
        if self.echo && !self.outputs.is_empty() {
            let out = self.outputs[self.rr % self.outputs.len()];
            self.rr += 1;
            self.trafs[out].rel += 1;
            self.kick();
        }
    }

    /// Returns what the batch moved: the writers' messages and bytes, the
    /// readers' messages and bytes, and the writers.
    fn totals(&self) -> [u64; 5] {
        let mut ret = [0; 5];
        for t in &self.trafs {
            let k = if t.write { 0 } else { 2 };
            ret[k] += t.tot;
            ret[k + 1] += t.bytes;
            ret[4] += u64::from(t.write);
        }
        ret
    }

    /// Reports the batch once it owes nothing: every traf moved its count,
    /// every sync answered and every acked publish settled (MaybeEmitReport).
    fn maybe_report(&mut self, c: &mut Client) {
        let b = &self.batch;
        let done = self.trafs.iter().all(|t| t.tot >= t.max);
        if b.open && b.nsync == 0 && b.ack_pending == 0 && done {
            self.report(c);
        }
    }

    /// Publishes the report of the batch, and closes it (EmitReport).  Closing
    /// the histogram's window freezes its summary, and a batch that timed
    /// nothing reports none.
    fn report(&mut self, c: &mut Client) {
        let b = std::mem::take(&mut self.batch);
        let [pub_msgs, pub_bytes, sub_msgs, sub_bytes, nwrite] = self.totals();
        let time = SystemTime::now();
        let tbeg = b.tbeg.unwrap_or(time);
        let wait = b.wait.map(|w| w / nwrite.max(1) as f64);
        let role = if self.echo {
            "echo"
        } else if nwrite > 0 {
            "pub"
        } else {
            "sub"
        };
        let elapsed = time.duration_since(tbeg).unwrap_or_default().as_secs_f64();
        let mut line = format!("{} report.x2bench", self.wname);
        line += &keyval("role", role);
        line += &keyval("gw", &self.gw);
        line += &keyval("time", &untime(time));
        line += &keyval("elapsed", &double(elapsed));
        line += &format!("  pub_msgs:{pub_msgs}  pub_bytes:{pub_bytes}");
        line += &format!("  sub_msgs:{sub_msgs}  sub_bytes:{sub_bytes}");
        line += &format!("  n_reject:{}  n_ack:{}", b.n_reject, b.n_ack);
        if let Some(r) = b.reason {
            line += &keyval("reason", &r.print());
        }
        line += &format!("  batch:{}", b.no);
        line += &keyval("tbeg", &untime(tbeg));
        line += &keyval("attach", &self.attach);
        line += &keyval("wait_credit", &double(wait[WAIT_CREDIT]));
        line += &keyval("wait_out", &double(wait[WAIT_OUT]));
        line += &format!("  n_ack_lost:{}", b.n_ack_lost);
        let ntimed = self.lat.n_sample();
        self.lat.snapshot();
        if ntimed > 0 {
            let lat = self.lat.report();
            line += &format!("  lat_nmsg:{ntimed}");
            line += &keyval("lat_p50_usec", &double(lat.p50_usec));
            line += &keyval("lat_p99_usec", &double(lat.p99_usec));
            line += &keyval("lat_p999_usec", &double(lat.p999_usec));
            line += &keyval("lat_max_usec", &double(lat.max_usec));
        }
        line += &format!("  lat_nneg:{}", b.lat_nneg);
        self.bus(c, &line);
    }

    /// Publishes `ready` once every stream of the open has answered, with each
    /// stream's eof (MaybeReady).
    fn maybe_ready(&mut self, c: &mut Client) {
        if self.trafs.iter().all(|t| t.eof.is_some()) {
            let head = format!("{} ready{}", self.wname, keyval("gen", &self.open_gen));
            let mut line = head.clone();
            for i in 0..self.trafs.len() {
                let t = &self.trafs[i];
                let frag = format!("{}  eof:{}", keyval("stream", &t.name), t.eof.unwrap_or(0));
                self.bus_add(c, &mut line, &head, &frag);
            }
            self.bus(c, &line);
        }
    }

    /// Replaces the worker's streams with the set the open TUP names: closes
    /// every stream it held, and opens the named ones (OpenSet).  The pace
    /// paces the reads of a worker that reads, and the writes otherwise.
    fn open_set(&mut self, c: &mut Client, tup: &Tuple) {
        for t in &self.trafs {
            if let Some(id) = t.fetch {
                let _ = c.fetch_abort(id, b"the traf closed");
            }
            let _ = c.close_open(t.open);
        }
        self.trafs.clear();
        self.by_fetch.clear();
        self.outputs.clear();
        self.batch = Batch::default();
        let mut pace = Pace::default();
        for (k, v) in &tup.attrs {
            let field = match k.as_str() {
                "rate" => &mut pace.rate,
                "period" => &mut pace.period,
                "duty" => &mut pace.duty,
                "quiet" => &mut pace.quiet,
                "decay" => &mut pace.decay,
                "peak" => &mut pace.peak,
                _ => continue,
            };
            *field = v.parse().unwrap_or(0.0);
        }
        pace.shape = match tup.get("shape") {
            "poisson" => Shape::Poisson,
            "onoff" => Shape::Onoff,
            "opra" => Shape::Opra,
            _ => Shape::Steady,
        };
        self.open_gen = tup.get("gen").to_string();
        self.msg_size = tup.get("msg_size").parse().unwrap_or(0);
        self.run = tup
            .get("run")
            .parse()
            .ok()
            .filter(|&run| run > 0)
            .unwrap_or(RUN_DEFAULT);
        let payload: Vec<u8> = (0..self.msg_size).map(|i| b'a' + (i % 26) as u8).collect();
        self.record = x2::raw_record(&payload);
        let reads = tup.attrs.iter().any(|(k, _)| k == "istream");
        self.echo = reads && tup.attrs.iter().any(|(k, _)| k == "ostream");
        let seed = 0x9e37_79b9_7f4a_7c15 ^ (u64::from(std::process::id()) << 16);
        for (k, v) in &tup.attrs {
            let write = k == "ostream";
            if (write || k == "istream") && !self.trafs.iter().any(|t| t.name == *v) {
                let i = self.trafs.len();
                let mut t = Traf {
                    name: v.clone(),
                    write,
                    open: c.request_id(),
                    ..Default::default()
                };
                if write != reads {
                    t.pace = pace;
                }
                t.pace.rng = seed ^ i as u64;
                let mode = if write {
                    Openmode::lane
                } else {
                    Openmode::read
                };
                let ret = c.open(t.open, v, mode, 0);
                self.trafs.push(t);
                if write {
                    self.outputs.push(i);
                }
                if let Err(r) = ret {
                    self.fail_line(c, "open", &x2tool::refusal_text("open", r));
                }
            }
        }
        self.maybe_ready(c);
    }

    /// Begins the batch the begin TUP names (StartBatch): wmsgs per write
    /// stream, rmsgs per follow read, and the range of every other read.  A
    /// relay's outputs share its reads in turn.
    fn start_batch(&mut self, c: &mut Client, tup: &Tuple) {
        let num = |k: &str| tup.get(k).parse::<u64>().unwrap_or(0);
        self.batch = Batch {
            open: true,
            no: num("batch") as u32,
            tbeg: Some(SystemTime::now()),
            ..Default::default()
        };
        // a message that arrived after the last batch's report belongs to no
        // batch, so the window the report closes starts empty
        self.lat.snapshot();
        let now = now();
        for t in &mut self.trafs {
            t.max = num(if t.write { "wmsgs" } else { "rmsgs" });
            t.tot = 0;
            t.bytes = 0;
            t.beg = t.seq;
            t.live = !t.write;
            t.block = None;
            t.pace.restart(now);
        }
        let mut range = None;
        for (k, v) in &tup.attrs {
            match (k.as_str(), range) {
                ("istream", _) => range = self.trafs.iter().position(|t| t.name == *v),
                ("beg", Some(i)) => {
                    self.trafs[i].beg = v.parse().unwrap_or(0);
                    self.trafs[i].live = false;
                }
                ("end", Some(i)) => {
                    let end: u64 = v.parse().unwrap_or(0);
                    self.trafs[i].max = end.saturating_sub(self.trafs[i].beg);
                }
                _ => {}
            }
        }
        let mut nread = 0;
        for t in self.trafs.iter_mut().filter(|t| !t.write) {
            t.seq = t.beg + t.max;
            nread += t.max;
        }
        let nout = self.outputs.len() as u64;
        for (k, &out) in self.outputs.iter().enumerate() {
            if self.echo {
                self.trafs[out].max = nread / nout + u64::from((k as u64) < nread % nout);
            }
        }
        self.rr = 0;
        for t in &mut self.trafs {
            let wait = if t.write {
                self.echo
            } else {
                t.pace.rate > 0.0
            };
            t.rel = if wait { 0 } else { t.max };
        }
        for i in 0..self.trafs.len() {
            if !self.trafs[i].write {
                self.read(c, i);
            }
        }
        self.kick();
        self.maybe_report(c);
    }

    /// Acts on one command-stream LINE addressed to this worker; a directive's
    /// leading chunks wait for its last (WorkerOnBusLine).
    fn on_bus_line(&mut self, c: &mut Client, line: &str) {
        let tup = Tuple::read(line);
        let wname = tup.get("wname");
        let ours = wname == self.wname || wname == "%";
        if ours && tup.get("more") == "Y" {
            for (k, v) in tup.attrs.iter().filter(|(k, _)| k != "more") {
                self.part += &keyval(k, v);
            }
        } else if ours {
            let whole = Tuple::read(&format!("{line}{}", std::mem::take(&mut self.part)));
            let start = whole.get("start").parse::<i64>().unwrap_or(0);
            let wait = (start - nanos(SystemTime::now())) as f64 / 1e9;
            if whole.head == "begin" && wait > 0.0 {
                self.held = Some((now() + wait, whole));
            } else if whole.head == "begin" {
                self.start_batch(c, &whole);
            } else if whole.head == "open" {
                self.open_set(c, &whole);
            }
        }
    }

    /// Publishes the worker's first refusal from the gateway, or of a request,
    /// as a fatal line, so the orchestrator ends the run naming it.
    fn fail_line(&mut self, c: &mut Client, reason: &str, text: &str) {
        if !self.fatal {
            self.fatal = true;
            let line = format!(
                "{} fatal{}{}",
                self.wname,
                keyval("reason", reason),
                keyval("text", text)
            );
            self.bus(c, &line);
        }
    }

    /// Takes one tick of the clock: the held bus lines, the status line every
    /// 5 seconds (WorkerStatusStep), a held begin whose instant came
    /// (BeginFire), and the paced trafs, since their deadlines pass with time
    /// alone.
    fn tick(&mut self, c: &mut Client) {
        let now = now();
        self.bus_flush(c);
        if now >= self.next_status {
            self.next_status = now + 5.0;
            let [p, _, s, _, _] = self.totals();
            let line = format!("{} status  pub_msgs:{p}  sub_msgs:{s}", self.wname);
            self.bus(c, &line);
        }
        if let Some((_, tup)) = self.held.take_if(|(at, _)| now >= *at) {
            self.start_batch(c, &tup);
        }
        for i in 0..self.trafs.len() {
            let t = &self.trafs[i];
            if t.pace.rate > 0.0 && t.tot < t.max && t.write {
                self.kick();
            } else if t.pace.rate > 0.0 && t.tot < t.max {
                self.read(c, i);
            }
        }
    }
}

impl Handler for Worker {
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        match ev {
            Event::AuthOk { addr, .. } => {
                self.gw = addr.to_string();
                if self.bus_open.is_none() {
                    let id = c.request_id();
                    self.bus_open = Some(id);
                    if let Err(r) = c.open(id, self.cmd_stream.clone(), Openmode::lane, 0) {
                        c.fail(x2tool::refusal_text("open", r));
                    }
                }
            }
            Event::Opened(m) if self.bus_open.map(|id| id.value) == Some(m.request_id.value) => {
                self.bus_sid = m.stream_id;
                if !m.reopen {
                    let id = c.request_id();
                    self.bus_fetch = Some(id);
                    let mut flags = FetchFlags::default();
                    flags.set_acklevel(1);
                    let _ = c.fetch(id, m.stream_id, m.eof, x2::TAIL, flags);
                    let hello = format!("{} hello", self.wname);
                    self.bus(c, &hello);
                }
            }
            // a traf's first answer binds it (TrafBind), and a writer's later
            // one, after a lost connection, publishes on from the eof
            Event::Opened(m) => {
                if let Some(t) = self
                    .trafs
                    .iter_mut()
                    .find(|t| t.open.value == m.request_id.value)
                {
                    t.sid = m.stream_id;
                    if t.eof.is_none() {
                        t.eof = Some(m.eof);
                        t.seq = m.eof;
                        self.maybe_ready(c);
                    } else if t.write {
                        t.seq = m.eof;
                        self.kick();
                    }
                }
            }
            Event::Records(r) if self.bus_fetch.map(|id| id.value) == Some(r.request_id.value) => {
                for m in x2::messages(&r, self.bus_sid) {
                    let line = String::from_utf8_lossy(m.data);
                    self.on_bus_line(c, line.trim_end_matches('\n'));
                }
            }
            // a message stamped later than it arrived came from a host whose
            // clock runs ahead: it is timed at zero, and counted.  Each message
            // counts its share of the record's header (OnTrafRecord)
            Event::Records(r) => {
                let Some(&i) = self.by_fetch.get(&r.request_id.value) else {
                    return;
                };
                let share = Txnmsg::decode(r.txnmsg)
                    .map_or(0, |t| Txnmsg::SIZE / usize::from(t.nmsg.max(1)))
                    as u64;
                let now = nanos(SystemTime::now());
                for m in x2::messages(&r, self.trafs[i].sid) {
                    let t = &self.trafs[i];
                    if t.tot < t.max {
                        let sent =
                            TrafMsg::decode(m.payload).map_or(0, |t| t.timestamps.x2traf.value);
                        if t.live && sent != 0 {
                            self.lat.record((now - sent).max(0) as u64, 1);
                            self.batch.lat_nneg += u64::from(sent > now);
                        }
                        self.count(i, m.payload.len() as u64 + share);
                    }
                }
                self.maybe_report(c);
            }
            Event::FetchEnd(m) => {
                if let Some(i) = self.by_fetch.remove(&m.request_id.value) {
                    self.trafs[i].fetch = None;
                    self.read(c, i);
                }
            }
            Event::SyncEnd(_) => {
                self.batch.nsync = self.batch.nsync.saturating_sub(1);
                self.maybe_report(c);
            }
            // every reject counts, the bus's own included, and only an answer
            // to a traffic publish pays an ack the batch owes (In_GUAckMsg)
            Event::Acked(m) => {
                let b = &mut self.batch;
                if m.stream_id.stream() != self.bus_sid.stream() && self.ack && b.ack_pending > 0 {
                    b.ack_pending -= 1;
                    b.n_ack += 1;
                }
                self.maybe_report(c);
            }
            Event::Rejected(m) => {
                let b = &mut self.batch;
                b.n_reject += 1;
                b.reason = b.reason.or(Some(m.reason));
                if m.stream_id.stream() != self.bus_sid.stream() && self.ack && b.ack_pending > 0 {
                    b.ack_pending -= 1;
                }
                self.maybe_report(c);
            }
            Event::PubRoom(_) => self.kick(),
            Event::GwError(m) => {
                let text = String::from_utf8_lossy(m.text).into_owned();
                self.fail_line(c, &m.reason.print(), &text);
            }
            // the gateway closed a writer's stream or refused its reopen, so no
            // reopen comes to send what the writer holds: the run ends on the
            // gateway's reason, as the C++ worker's In_GUErrorMsg ends it.  A
            // write role the worker's own open closed belongs to no traf now
            Event::WriteEnd(m)
                if self
                    .trafs
                    .iter()
                    .any(|t| t.write && t.open.value == m.request_id.value) =>
            {
                let (reason, text) = if m.why == UAWriteEndMsg::why_closed {
                    (
                        m.closereason.print(),
                        String::from("the gateway closed the stream"),
                    )
                } else {
                    (
                        m.reason.print(),
                        String::from_utf8_lossy(m.text).into_owned(),
                    )
                };
                self.fail_line(c, &reason, &text);
            }
            // a lost connection loses the acks it owed: the client holds one
            // connection, so its drop settles every ack a batch owes, where the
            // C++ worker waits out the gateway's deadline (AckWaitTimeout).  The
            // report waits with the bus lines for the reconnect (bus)
            Event::Disconnected { .. } => {
                let b = &mut self.batch;
                b.n_ack_lost += b.ack_pending;
                b.ack_pending = 0;
                self.maybe_report(c);
            }
            _ => {}
        }
    }
}

/// Reads the command line, connects, and runs the worker until it is stopped.
/// Returns the exit code.
fn run() -> Result<u8, String> {
    let known = [
        "wname",
        "cmd_stream",
        "gw",
        "datagw",
        "attach",
        "pubcredit",
        "ack",
        "acklevel",
        "netproto",
        "user",
        "r",
        "hbtimeout",
    ];
    let cmd = x2tool::parse(x2::args().into_iter(), &known)?;
    let netproto = cmd.str("netproto", "x2");
    if netproto != "x2" {
        return Err(format!(
            "-netproto:{netproto}: only the C++ x2bench speaks a facade protocol"
        ));
    }
    let wname = cmd.str("wname", "x2bench-0-0");
    // the wname is the worker's identity, as the C++ worker's Main holds it
    let proc_id = lib_ams::parse_proc_id(&wname, Proctype::x2bench)
        .ok_or_else(|| format!("x2bench: bad wname{}", keyval("wname", &wname)))?;
    // the C++ worker's dials: three passes per outage, a second apart
    let mut opts = x2tool::options(&cmd, "x2bench", "0")?;
    opts.conn_max_retry = 3;
    opts.conn_backoff = Duration::from_secs(1);
    opts.pubcredit = cmd.flag_or("pubcredit", true)?;
    opts.hbtimeout = u32::try_from(cmd.int("hbtimeout", 0)?).map_err(|e| e.to_string())?;
    if opts.proc.is_none() {
        // the dealt gateway first, then the rest of the roster to pass on to;
        // the gateway tells two clients' reads apart by their proc id
        let datagw = cmd.str("datagw", "");
        opts.gw.retain(|g| *g != datagw);
        if !datagw.is_empty() {
            opts.gw.insert(0, datagw);
        }
        opts.proc_id = Some(proc_id);
    }
    let mut w = Worker {
        wname,
        cmd_stream: cmd.str("cmd_stream", "/public/perfcmd"),
        attach: cmd.str("attach", "sock"),
        ack: cmd.flag("ack")?,
        acklevel: u8::try_from(cmd.int("acklevel", 1)?).map_err(|e| e.to_string())?,
        lat: Lathist::new("lat-x2bench", 0.05),
        next_status: now() + 5.0,
        ..Default::default()
    };
    let (pump, feed) = Input::queue(|w: &mut Worker, c: &mut Client, ()| w.pump(c), |_, _| {});
    w.pump = Some(feed);
    // x2sup stops a userproc with SIGTERM, which ends the loop as the C++
    // worker's handler ends its main loop
    let stop = x2tool::stop_on_signal(|_: &mut Worker, c: &mut Client| {
        let _ = c.leave();
    })
    .map_err(|e| format!("x2: {e}"))?;
    let mut inputs = vec![
        pump.gate(|_, c| c.queued() < OUT_ROOM),
        Input::every(Duration::from_millis(1), Worker::tick),
        stop,
    ];
    let watch_stdin = opts.proc.is_none();
    if watch_stdin {
        // the orchestrator holds this worker's standard input, and closes it
        // when the run ends
        inputs.push(Input::lines(
            io::BufReader::new(io::stdin()),
            |_, _, _| {},
            |_, c: &mut Client, _| {
                let _ = c.leave();
            },
        ));
    }
    let ret = x2::run(&opts, &mut w, inputs).map_err(|e| e.to_string());
    // say why the loop ended, as the C++ worker does
    println!(
        "x2bench.loop_end{}{}",
        keyval("watch_stdin", if watch_stdin { "Y" } else { "N" }),
        keyval("exit_code", if ret.is_ok() { "0" } else { "1" })
    );
    ret.map(|()| 0)
}

fn main() -> ExitCode {
    match run() {
        Ok(code) => ExitCode::from(code),
        Err(text) => {
            eprintln!("x2bench.error {text:?}");
            ExitCode::FAILURE
        }
    }
}
