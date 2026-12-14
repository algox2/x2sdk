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
// Target: rslib_ams (custom) -- The Rust port of lib_ams: the ring pair of a native-api userproc
// Source: rs/lib_ams/src/metric.rs
//

//! The metric database of one process, as lib_ams keeps it
//! (cpp/lib_ams/metric.cpp), and its publication to the node's monitor.
//!
//! x2sup makes a native-api userproc's metrics ring, `prmon`, before the fork
//! and registers x2mon as its reader.  The process defines each metric once
//! ([`MetricDb::def`]), under `<owner>.<name>` where the owner is the userproc
//! name, sets its value as it changes, and calls [`MetricDb::publish`] on a
//! cadence of its own.  The publish step writes a metric's definition,
//! x2.DefMetricMsg, the first time it runs for the metric, and then an
//! x2.PubMetricMsg each time the value moved; a retired metric goes out as an
//! x2.UndefMetricMsg.  x2mon keys the samples by the metric's id, the proc id
//! and an index that is never handed out twice, and the name and the label
//! tuple travel once, in the definition.
//!
//! The step never waits for room.  A message the ring refuses stays queued, in
//! order, for the next call, so a monitor that stops reading costs the
//! producer nothing but its unsent samples, and a later sample of a metric
//! replaces the one still queued.
//!
//! The prmon ring is the sink the crate provides ([`RingWriter`]), and
//! [`MetricSink`] is what a sink implements.  A sink that starts afresh,
//! holding none of the definitions written before, reports it as a new
//! [`MetricSink::epoch`], and the database then defines every metric again on
//! it.

use std::collections::{BTreeMap, VecDeque};
use std::io;
use std::path::Path;
use std::time::{SystemTime, UNIX_EPOCH};

use x2gen::Encode;
use x2gen::algo::UnTime;
use x2gen::ams::ProcId;
use x2gen::x2::{
    DefMetricMsg, MetricId, MetricSource, MetricType, PubMetricMsg, UndefMetricMsg, Unit,
};

use crate::shm::{ProcSpec, RingWriter};

/// Where a [`MetricDb`] writes its messages: the node's monitor, over the ring
/// x2sup made ([`RingWriter`]), or a gateway session that publishes them for
/// the process.  A write returns false when the sink has no room for the
/// message now, and the database keeps it for the next publish.
pub trait MetricSink: Send {
    /// Returns the longest message the sink takes.  A definition longer than
    /// this is never sent.
    fn max_msg(&self) -> usize;
    /// Writes the definition MSG.
    fn def(&mut self, msg: &DefMetricMsg) -> bool;
    /// Writes the sample MSG.
    fn sample(&mut self, msg: &PubMetricMsg) -> bool;
    /// Writes the retirement MSG.
    fn undef(&mut self, msg: &UndefMetricMsg) -> bool;
    /// Tells the reader that a publish wrote something.
    fn wake(&mut self) {}
    /// Returns the sink's epoch, which moves whenever the sink starts afresh
    /// with none of the definitions written before: a gateway session counts
    /// its logins.  A ring never starts afresh.
    fn epoch(&self) -> u64 {
        0
    }
}

/// Writes MSG to RING, and returns false when the ring has no room for it.
fn ring_write<M: Encode>(ring: &mut RingWriter, msg: &M) -> bool {
    let mut buf = Vec::with_capacity(msg.size());
    msg.encode_into(&mut buf);
    ring.try_write(&buf)
}

impl MetricSink for RingWriter {
    fn max_msg(&self) -> usize {
        RingWriter::max_msg(self)
    }

    fn def(&mut self, msg: &DefMetricMsg) -> bool {
        ring_write(self, msg)
    }

    fn sample(&mut self, msg: &PubMetricMsg) -> bool {
        ring_write(self, msg)
    }

    fn undef(&mut self, msg: &UndefMetricMsg) -> bool {
        ring_write(self, msg)
    }

    fn wake(&mut self) {
        RingWriter::wake(self)
    }
}

/// A metric of a [`MetricDb`], by its index.  It stays valid until the metric
/// is retired, and a handle of a retired metric names nothing.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct MetricHandle(u32);

/// One metric: what its definition says, and its latest sample.
struct Row {
    name: String,
    label: String,
    typ: MetricType,
    unit: Unit,
    boost: bool,
    def_sent: bool,
    /// The row is on the publish queue.
    queued: bool,
    tlast: UnTime,
    vlast: u64,
    n: u64,
}

/// What one call of [`MetricDb::publish`] did.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct PublishStats {
    /// Definitions the ring took.
    pub n_def: u64,
    /// Samples the ring took.
    pub n_pub: u64,
    /// Retirements the ring took.
    pub n_undef: u64,
    /// Definitions longer than the ring's longest message, which are never
    /// sent, so their metrics stay unknown to the monitor.
    pub n_toolong: u64,
    /// True when the sink refused a message, which is queued for the next call.
    pub refused: bool,
}

/// The metrics one process defines, and the sink they are published on.
pub struct MetricDb {
    proc_id: ProcId,
    owner: String,
    /// The next metric index to hand out.  It only grows, so an index is never
    /// given to a second metric: x2mon resolves a sample by its id alone, and
    /// a reused index would land one metric's samples on another.
    next_index: u32,
    rows: BTreeMap<u32, Row>,
    by_name: BTreeMap<String, u32>,
    /// The metrics whose definition or sample is due, in the order they became due.
    queue: VecDeque<u32>,
    /// The retirements due, sent ahead of anything else on the queue.
    undef: VecDeque<u32>,
    sink: Option<Box<dyn MetricSink>>,
    /// The sink's epoch the definitions sent so far were written in.
    epoch: u64,
}

/// Returns the current time as an algo.UnTime, nanoseconds since the epoch.
fn now() -> UnTime {
    let ns = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map_or(0, |d| d.as_nanos().min(i64::MAX as u128) as i64);
    UnTime { value: ns }
}

/// Returns the label tuple of a metric in the Prometheus FAMILY with the
/// labels ATTRS, printed as lib_ams callers print one with Keyval: the family as
/// the head, and each label an attribute, its value as ssim.
pub fn label_tuple(family: &str, attrs: &[(&str, &str)]) -> String {
    let mut ret = family.to_string();
    for (key, value) in attrs {
        ret.push_str(&algo_lib::keyval(key, value));
    }
    ret
}

impl MetricDb {
    /// Returns an empty database for the process PROC_ID whose metrics are
    /// stored under OWNER, publishing on RING.  With no ring, metrics are kept
    /// and never sent.
    pub fn new(proc_id: ProcId, owner: &str, ring: Option<RingWriter>) -> MetricDb {
        let sink = ring.map(|r| Box::new(r) as Box<dyn MetricSink>);
        MetricDb::with_sink(proc_id, owner, sink)
    }

    /// Returns an empty database for the process PROC_ID whose metrics are
    /// stored under OWNER, publishing on SINK.  With no sink, metrics are kept
    /// and never sent.
    pub fn with_sink(proc_id: ProcId, owner: &str, sink: Option<Box<dyn MetricSink>>) -> MetricDb {
        let epoch = sink.as_ref().map_or(0, |s| s.epoch());
        MetricDb {
            proc_id,
            owner: owner.to_string(),
            next_index: 0,
            rows: BTreeMap::new(),
            by_name: BTreeMap::new(),
            queue: VecDeque::new(),
            undef: VecDeque::new(),
            sink,
            epoch,
        }
    }

    /// Publishes on SINK from here on, a sink that holds none of the
    /// definitions written so far: the next publish defines every metric
    /// again on it.
    pub fn set_sink(&mut self, sink: Box<dyn MetricSink>) {
        self.epoch = sink.epoch();
        self.sink = Some(sink);
        self.restate();
    }

    /// Owes the sink every definition and every value again, in the order the
    /// metrics were defined, and drops the retirements due: the sink holds no
    /// definition for them to retire.  The send list is emptied first, so a
    /// metric set while the old sink was away goes out in its place, not ahead
    /// of the definitions before it.
    fn restate(&mut self) {
        self.undef.clear();
        self.queue.clear();
        let indexes: Vec<u32> = self.rows.keys().copied().collect();
        for index in indexes {
            if let Some(row) = self.rows.get_mut(&index) {
                row.def_sent = false;
                row.queued = false;
            }
            self.enqueue(index);
        }
    }

    /// Returns the database of the userproc SPEC describes, publishing on the
    /// metrics ring x2sup made for it.  None when the spec names no ring, or
    /// names one that does not exist: x2sup makes the ring before the fork only
    /// on a node with a monitor, so a missing one is a node with no monitor,
    /// and the process runs without publishing, as a C++ one does.  A ring that
    /// exists and cannot be opened for writing is an error: another writer
    /// holds it.
    pub fn open(spec: &ProcSpec) -> io::Result<Option<MetricDb>> {
        let mut ret = None;
        if let Some(path) = spec.prmon_path.as_ref().filter(|p| Path::new(p).exists()) {
            let ring = RingWriter::open(path, &spec.prmon_wake)?;
            ret = Some(MetricDb::new(spec.proc_id, &spec.owner, Some(ring)));
        }
        Ok(ret)
    }

    /// Returns the name this process's metrics are stored under.
    pub fn owner(&self) -> &str {
        &self.owner
    }

    /// Defines the metric `<owner>.NAME` of TYPE in UNIT, and returns it.
    /// LABEL is the metric's label tuple, printed: its head is the Prometheus
    /// family as Prometheus reads it, and each attribute a label.  Empty leaves
    /// the metric off the Prometheus page.  BOOST marks the metric boostable,
    /// fixed from the definition on.  None when the name is already defined:
    /// the name is the metric's identity at the monitor, so two definitions of
    /// it would be one metric.
    ///
    /// The definition is queued at once, so the monitor learns of the metric
    /// before it holds a sample, and a counter reads zero from the moment it
    /// exists rather than appearing at its first value.
    pub fn def(
        &mut self,
        name: &str,
        typ: MetricType,
        unit: Unit,
        boost: bool,
        label: &str,
    ) -> Option<MetricHandle> {
        let name = format!("{}.{name}", self.owner);
        let mut ret = None;
        if !self.by_name.contains_key(&name) {
            let index = self.next_index;
            self.next_index += 1;
            self.by_name.insert(name.clone(), index);
            self.rows.insert(
                index,
                Row {
                    name,
                    label: label.to_string(),
                    typ,
                    unit,
                    boost,
                    def_sent: false,
                    queued: false,
                    tlast: UnTime::default(),
                    vlast: 0,
                    n: 0,
                },
            );
            self.enqueue(index);
            ret = Some(MetricHandle(index));
        }
        ret
    }

    /// Returns the metric `<owner>.NAME`, when it is defined.
    pub fn find(&self, name: &str) -> Option<MetricHandle> {
        self.by_name
            .get(&format!("{}.{name}", self.owner))
            .map(|&i| MetricHandle(i))
    }

    /// Puts the row INDEX on the publish queue, once.
    fn enqueue(&mut self, index: u32) {
        if let Some(row) = self.rows.get_mut(&index)
            && !row.queued
        {
            row.queued = true;
            self.queue.push_back(index);
        }
    }

    /// Sets METRIC to VALUE, counting one update, when VALUE differs from the
    /// value it holds, as lib_ams::UpdateMetric does: a repeat tells a reader
    /// nothing.
    pub fn set(&mut self, metric: MetricHandle, value: u64) {
        if let Some(row) = self.rows.get(&metric.0)
            && row.vlast != value
        {
            let n = row.n + 1;
            self.sample(metric, value, n);
        }
    }

    /// Sets METRIC to VALUE with N updates in all, when either differs from the
    /// sample it holds, as lib_ams::UpdateMetricN does.  A pair such as a
    /// latency total and its sample count moves as one.
    pub fn set_n(&mut self, metric: MetricHandle, value: u64, n: u64) {
        if let Some(row) = self.rows.get(&metric.0)
            && (row.vlast != value || row.n != n)
        {
            self.sample(metric, value, n);
        }
    }

    /// Sets METRIC to VALUE and publishes it even when VALUE repeats, as
    /// lib_ams::TouchMetric does, for a figure recomputed over each window,
    /// whose repeat is still a fresh reading.
    pub fn touch(&mut self, metric: MetricHandle, value: u64) {
        if let Some(row) = self.rows.get(&metric.0) {
            let n = row.n + 1;
            self.sample(metric, value, n);
        }
    }

    /// Adds DELTA to METRIC's value.
    pub fn inc(&mut self, metric: MetricHandle, delta: u64) {
        if let Some(row) = self.rows.get(&metric.0) {
            let value = row.vlast.wrapping_add(delta);
            self.set(metric, value);
        }
    }

    /// Returns METRIC's label tuple, as its definition carries it.
    pub fn label(&self, metric: MetricHandle) -> Option<&str> {
        self.rows.get(&metric.0).map(|r| r.label.as_str())
    }

    /// Returns METRIC's value and its count of updates.
    pub fn value(&self, metric: MetricHandle) -> Option<(u64, u64)> {
        self.rows.get(&metric.0).map(|r| (r.vlast, r.n))
    }

    /// Records the sample VALUE, N for METRIC, stamped now, and queues it.
    fn sample(&mut self, metric: MetricHandle, value: u64, n: u64) {
        if let Some(row) = self.rows.get_mut(&metric.0) {
            row.vlast = value;
            row.n = n;
            row.tlast = now();
            self.enqueue(metric.0);
        }
    }

    /// Retires METRIC: its row is deleted and, when the monitor was told of it,
    /// a retirement is queued, so a subscriber drops the name rather than hold
    /// it stale.  The index is never handed out again.
    pub fn undef(&mut self, metric: MetricHandle) {
        if let Some(row) = self.rows.remove(&metric.0) {
            self.by_name.remove(&row.name);
            if row.def_sent {
                self.undef.push_back(metric.0);
            }
        }
    }

    /// Writes what is due to the sink until nothing is due or the sink refuses
    /// a message, and wakes the reader when anything was written.  Retirements
    /// go first, then each queued metric's definition when it was never sent
    /// and its sample when it holds one.  What the sink refuses stays at the
    /// head of its queue.  A sink whose epoch moved holds none of the
    /// definitions, so every metric is owed to it again first.  With no sink,
    /// nothing is due: the queues are dropped, as lib_ams drains its list
    /// while there is no ring.
    pub fn publish(&mut self) -> PublishStats {
        let mut stats = PublishStats::default();
        let epoch = self.sink.as_ref().map(|s| s.epoch());
        let Some(epoch) = epoch else {
            self.undef.clear();
            for index in self.queue.drain(..) {
                if let Some(row) = self.rows.get_mut(&index) {
                    row.queued = false;
                }
            }
            return stats;
        };
        if epoch != self.epoch {
            self.epoch = epoch;
            self.restate();
        }
        let Some(sink) = self.sink.as_mut() else {
            return stats;
        };
        while let Some(&index) = self.undef.front() {
            let msg = UndefMetricMsg {
                metric_id: MetricId {
                    proc_id: self.proc_id,
                    index,
                },
            };
            if !sink.undef(&msg) {
                stats.refused = true;
                break;
            }
            self.undef.pop_front();
            stats.n_undef += 1;
        }
        while !stats.refused
            && let Some(&index) = self.queue.front()
        {
            let id = MetricId {
                proc_id: self.proc_id,
                index,
            };
            let mut done = true;
            if let Some(row) = self.rows.get_mut(&index) {
                if !row.def_sent {
                    let msg = DefMetricMsg {
                        metric_id: id,
                        metric_type: row.typ,
                        metric_unit: row.unit,
                        metric_source: MetricSource::none,
                        metric_boost: row.boost,
                        metric_name: row.name.as_bytes(),
                        label: row.label.as_bytes(),
                    };
                    if msg.size() > sink.max_msg() {
                        stats.n_toolong += 1;
                    } else if sink.def(&msg) {
                        row.def_sent = true;
                        stats.n_def += 1;
                    } else {
                        stats.refused = true;
                        done = false;
                    }
                }
                if row.def_sent && row.n > 0 {
                    let msg = PubMetricMsg {
                        id,
                        tlast: row.tlast,
                        vlast: row.vlast,
                        n: row.n,
                    };
                    if sink.sample(&msg) {
                        stats.n_pub += 1;
                    } else {
                        stats.refused = true;
                        done = false;
                    }
                }
                if done {
                    row.queued = false;
                }
            }
            if done {
                self.queue.pop_front();
            }
        }
        if stats.n_def + stats.n_pub + stats.n_undef > 0 {
            sink.wake();
        }
        stats
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::shm::make_test_ring;
    use std::os::unix::fs::FileExt;
    use x2gen::ams::{Shmember, Shmhdr};

    /// A directory of its own for one test's ring files.
    fn test_dir(name: &str) -> String {
        let dir = std::env::temp_dir().join(format!("x2-metric-{}-{name}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        dir.to_str().unwrap().to_string()
    }

    /// What a reader decodes off the ring.
    #[derive(Debug, PartialEq)]
    enum Msg {
        Def {
            index: u32,
            name: String,
            label: String,
            typ: MetricType,
            unit: Unit,
        },
        Pub {
            index: u32,
            vlast: u64,
            n: u64,
        },
        Undef {
            index: u32,
        },
    }

    /// The monitor's half, reading the ring file on its own: consumes every
    /// message its slot has not read, decodes each with the generated codecs,
    /// and advances the slot past them.
    struct Monitor {
        file: std::fs::File,
    }

    impl Monitor {
        fn open(path: &str) -> Monitor {
            let file = std::fs::OpenOptions::new()
                .read(true)
                .write(true)
                .open(path)
                .unwrap();
            Monitor { file }
        }

        fn u32_at(&self, off: usize) -> u32 {
            let mut b = [0u8; 4];
            self.file.read_exact_at(&mut b, off as u64).unwrap();
            u32::from_le_bytes(b)
        }

        fn u64_at(&self, off: usize) -> u64 {
            let mut b = [0u8; 8];
            self.file.read_exact_at(&mut b, off as u64).unwrap();
            u64::from_le_bytes(b)
        }

        fn read(&self) -> Vec<Msg> {
            let mask = self.u32_at(Shmhdr::Off_offset_mask) as u64;
            let datastart = self.u32_at(Shmhdr::Off_datastart) as u64;
            let woff = self.u64_at(Shmhdr::Off_woff);
            let slot = Shmhdr::Sizeof + Shmember::Off_offset;
            let mut roff = self.u64_at(slot);
            let mut ret = Vec::new();
            while roff < woff {
                let at = datastart + (roff & mask);
                let mut head = [0u8; 8];
                self.file.read_exact_at(&mut head, at).unwrap();
                let typ = u32::from_le_bytes(head[0..4].try_into().unwrap());
                let len = u32::from_le_bytes(head[4..8].try_into().unwrap()) as usize;
                let mut msg = vec![0u8; len];
                self.file.read_exact_at(&mut msg, at).unwrap();
                ret.push(match typ {
                    DefMetricMsg::TYPE => {
                        let m = DefMetricMsg::decode(&msg).unwrap();
                        Msg::Def {
                            index: m.metric_id.index,
                            name: String::from_utf8(m.metric_name.to_vec()).unwrap(),
                            label: String::from_utf8(m.label.to_vec()).unwrap(),
                            typ: m.metric_type,
                            unit: m.metric_unit,
                        }
                    }
                    PubMetricMsg::TYPE => {
                        let m = PubMetricMsg::decode(&msg).unwrap();
                        assert!(m.tlast.value > 0, "a sample carries its time");
                        Msg::Pub {
                            index: m.id.index,
                            vlast: m.vlast,
                            n: m.n,
                        }
                    }
                    UndefMetricMsg::TYPE => Msg::Undef {
                        index: UndefMetricMsg::decode(&msg).unwrap().metric_id.index,
                    },
                    other => panic!("unexpected message type {other}"),
                });
                roff = (roff + len as u64 + 63) & !63;
            }
            self.file
                .write_all_at(&roff.to_le_bytes(), slot as u64)
                .unwrap();
            ret
        }
    }

    /// A database over a fresh ring in DIR, as a userproc named `meng` sees it.
    fn db(dir: &str, mask: u32) -> (MetricDb, Monitor) {
        let path = format!("{dir}/x2-user-0-3.prmon-0.ams");
        make_test_ring(&path, mask, 4096);
        let spec =
            crate::parse_proc_spec(&format!("id:user-0-3,prefix:{dir}/x2,in:a,out:b,nick:meng"))
                .unwrap();
        assert_eq!(spec.prmon_path.as_deref(), Some(path.as_str()));
        let db = MetricDb::open(&spec).unwrap().unwrap();
        (db, Monitor::open(&path))
    }

    // Define a counter and a gauge, set them, publish, and read the ring as the
    // monitor would:
    // 1. Define meng.rows and meng.depth and publish: both definitions go out,
    //    under the owner's name, with their tuples, and no sample.
    // 2. Set rows twice and depth once, and publish: one sample each, the
    //    latest, with its count.
    // 3. Set depth to the value it holds and publish: nothing goes out.
    // 4. Retire depth and publish: its retirement goes out, and its name can
    //    be defined again under a new index.
    #[test]
    fn a_metric_is_defined_sampled_and_retired_on_the_ring() {
        let dir = test_dir("roundtrip");
        let (mut db, mon) = db(&dir, 65535);
        let rows = db
            .def(
                "rows",
                MetricType::counter,
                Unit::count,
                false,
                "app_rows proc:meng",
            )
            .unwrap();
        let depth = db
            .def("depth", MetricType::gauge, Unit::count, false, "")
            .unwrap();
        assert!(
            db.def("rows", MetricType::counter, Unit::count, false, "")
                .is_none()
        );
        let stats = db.publish();
        assert_eq!((stats.n_def, stats.n_pub), (2, 0));
        assert_eq!(
            mon.read(),
            vec![
                Msg::Def {
                    index: 0,
                    name: "meng.rows".into(),
                    label: "app_rows proc:meng".into(),
                    typ: MetricType::counter,
                    unit: Unit::count,
                },
                Msg::Def {
                    index: 1,
                    name: "meng.depth".into(),
                    label: "".into(),
                    typ: MetricType::gauge,
                    unit: Unit::count,
                },
            ]
        );
        db.inc(rows, 3);
        db.inc(rows, 4);
        db.set(depth, 9);
        db.publish();
        assert_eq!(
            mon.read(),
            vec![
                Msg::Pub {
                    index: 0,
                    vlast: 7,
                    n: 2
                },
                Msg::Pub {
                    index: 1,
                    vlast: 9,
                    n: 1
                },
            ]
        );
        db.set(depth, 9);
        assert_eq!(db.publish(), PublishStats::default());
        assert!(mon.read().is_empty());
        db.undef(depth);
        db.publish();
        assert_eq!(mon.read(), vec![Msg::Undef { index: 1 }]);
        assert_eq!(db.find("depth"), None);
        let again = db
            .def("depth", MetricType::gauge, Unit::count, false, "")
            .unwrap();
        assert_eq!(again, MetricHandle(2));
        std::fs::remove_dir_all(dir).unwrap();
    }

    // A ring with no room refuses, and the publish neither waits nor loses the
    // metric: once the monitor reads, the next publish carries the latest
    // sample.
    #[test]
    fn a_full_ring_holds_the_queue_for_the_next_publish() {
        let dir = test_dir("full");
        // a body of 16 KiB with 4 KiB messages leaves room for a few 64-byte
        // slots below the write limit
        let (mut db, mon) = db(&dir, 16383);
        let handles: Vec<_> = (0..200)
            .map(|i| {
                db.def(&format!("m{i}"), MetricType::gauge, Unit::count, false, "")
                    .unwrap()
            })
            .collect();
        for (i, &h) in handles.iter().enumerate() {
            db.set(h, i as u64 + 1);
        }
        let first = db.publish();
        assert!(first.refused);
        let mut seen = mon.read();
        assert!(!seen.is_empty());
        for (i, &h) in handles.iter().enumerate() {
            db.set(h, i as u64 + 1000);
        }
        let mut rounds = 0;
        loop {
            let stats = db.publish();
            seen.extend(mon.read());
            rounds += 1;
            if !stats.refused {
                break;
            }
            assert!(rounds < 1000, "the queue never drained");
        }
        for i in 0..200u32 {
            assert!(
                seen.iter()
                    .any(|m| matches!(m, Msg::Def { index, .. } if *index == i))
            );
            let last = seen
                .iter()
                .rev()
                .find_map(|m| match m {
                    Msg::Pub { index, vlast, .. } if *index == i => Some(*vlast),
                    _ => None,
                })
                .unwrap();
            assert_eq!(last, u64::from(i) + 1000);
        }
        std::fs::remove_dir_all(dir).unwrap();
    }

    // A label tuple reads back as the family and its labels, a value with a
    // space or a quote among them.
    #[test]
    fn a_label_tuple_reads_back() {
        let label = label_tuple("app_ops", &[("proc", "meng"), ("op", "a \"b\"")]);
        let tuple = algo_lib::Tuple::read(&label);
        assert_eq!(tuple.head, "app_ops");
        assert_eq!(tuple.get("proc"), "meng");
        assert_eq!(tuple.get("op"), "a \"b\"");
    }

    // A spec with no prefix names no ring, and the database it would make is
    // none; one whose ring is missing is a node with no monitor, and is none
    // too.
    #[test]
    fn open_makes_no_database_without_the_ring_the_spec_names() {
        let spec = crate::parse_proc_spec("id:user-0-3,in:a,out:b").unwrap();
        assert!(spec.prmon_path.is_none());
        assert_eq!(spec.owner, "user-0-3");
        assert!(MetricDb::open(&spec).unwrap().is_none());
        let dir = test_dir("missing");
        let spec =
            crate::parse_proc_spec(&format!("id:user-0-3,prefix:{dir}/x2,in:a,out:b")).unwrap();
        assert!(MetricDb::open(&spec).unwrap().is_none());
        std::fs::remove_dir_all(dir).unwrap();
    }

    /// A sink that records what it is handed, as a gateway session would
    /// carry it, with an epoch and a room the test moves.
    #[derive(Clone, Default)]
    struct TestSink {
        log: std::sync::Arc<std::sync::Mutex<Vec<Msg>>>,
        epoch: std::sync::Arc<std::sync::atomic::AtomicU64>,
        /// Messages the sink still takes; refused once it is spent.
        room: std::sync::Arc<std::sync::atomic::AtomicUsize>,
    }

    impl TestSink {
        fn take(&self, msg: Msg) -> bool {
            use std::sync::atomic::Ordering;
            let ok = self
                .room
                .fetch_update(Ordering::Relaxed, Ordering::Relaxed, |r| r.checked_sub(1))
                .is_ok();
            if ok {
                self.log.lock().unwrap().push(msg);
            }
            ok
        }

        fn drain(&self) -> Vec<Msg> {
            std::mem::take(&mut *self.log.lock().unwrap())
        }
    }

    impl MetricSink for TestSink {
        fn max_msg(&self) -> usize {
            4096
        }

        fn def(&mut self, msg: &DefMetricMsg) -> bool {
            self.take(Msg::Def {
                index: msg.metric_id.index,
                name: String::from_utf8(msg.metric_name.to_vec()).unwrap(),
                label: String::from_utf8(msg.label.to_vec()).unwrap(),
                typ: msg.metric_type,
                unit: msg.metric_unit,
            })
        }

        fn sample(&mut self, msg: &PubMetricMsg) -> bool {
            self.take(Msg::Pub {
                index: msg.id.index,
                vlast: msg.vlast,
                n: msg.n,
            })
        }

        fn undef(&mut self, msg: &UndefMetricMsg) -> bool {
            self.take(Msg::Undef {
                index: msg.metric_id.index,
            })
        }

        fn epoch(&self) -> u64 {
            self.epoch.load(std::sync::atomic::Ordering::Relaxed)
        }
    }

    /// The definition of the gauge INDEX named NAME, with no label.
    fn gauge_def(index: u32, name: &str) -> Msg {
        Msg::Def {
            index,
            name: name.into(),
            label: "".into(),
            typ: MetricType::gauge,
            unit: Unit::count,
        }
    }

    // Publish through a sink whose session is replaced, and check that the new
    // session is given every metric again:
    // 1. Define the gauges cli.a and cli.b, set them, and publish: both
    //    definitions and both samples go out.
    // 2. Retire b, and move the sink to a new epoch before the next publish.
    // 3. Publish: a's definition and its sample go out again, and b's
    //    retirement does not, since the new session never held b.
    // 4. Set a and publish: only its sample goes out.
    #[test]
    fn a_new_epoch_is_given_every_definition_again() {
        let sink = TestSink::default();
        sink.room
            .store(usize::MAX, std::sync::atomic::Ordering::Relaxed);
        let mut db = MetricDb::with_sink(ProcId::default(), "cli", Some(Box::new(sink.clone())));
        let a = db
            .def("a", MetricType::gauge, Unit::count, false, "")
            .unwrap();
        let b = db
            .def("b", MetricType::gauge, Unit::count, false, "")
            .unwrap();
        db.set(a, 5);
        db.set(b, 6);
        db.publish();
        assert_eq!(
            sink.drain(),
            vec![
                gauge_def(0, "cli.a"),
                Msg::Pub {
                    index: 0,
                    vlast: 5,
                    n: 1
                },
                gauge_def(1, "cli.b"),
                Msg::Pub {
                    index: 1,
                    vlast: 6,
                    n: 1
                },
            ]
        );
        db.undef(b);
        sink.epoch.store(1, std::sync::atomic::Ordering::Relaxed);
        db.publish();
        assert_eq!(
            sink.drain(),
            vec![
                gauge_def(0, "cli.a"),
                Msg::Pub {
                    index: 0,
                    vlast: 5,
                    n: 1
                }
            ]
        );
        db.set(a, 7);
        db.publish();
        assert_eq!(
            sink.drain(),
            vec![Msg::Pub {
                index: 0,
                vlast: 7,
                n: 2
            }]
        );
    }

    // A sink that refuses keeps the rest queued in order, and a sink set in
    // place of another is given the table again:
    // 1. Give the sink room for one message, define two gauges, and publish:
    //    the first definition goes out and the publish reports the refusal.
    // 2. Give it room and publish: the second definition goes out, alone.
    // 3. Set a fresh sink, and publish: both definitions go out on it.
    #[test]
    fn a_refused_message_waits_and_a_new_sink_is_restated() {
        use std::sync::atomic::Ordering;
        let sink = TestSink::default();
        sink.room.store(1, Ordering::Relaxed);
        let mut db = MetricDb::with_sink(ProcId::default(), "cli", Some(Box::new(sink.clone())));
        db.def("a", MetricType::gauge, Unit::count, false, "")
            .unwrap();
        db.def("b", MetricType::gauge, Unit::count, false, "")
            .unwrap();
        let first = db.publish();
        assert!(first.refused);
        assert_eq!(sink.drain(), vec![gauge_def(0, "cli.a")]);
        sink.room.store(usize::MAX, Ordering::Relaxed);
        let second = db.publish();
        assert!(!second.refused);
        assert_eq!(sink.drain(), vec![gauge_def(1, "cli.b")]);
        let fresh = TestSink::default();
        fresh.room.store(usize::MAX, Ordering::Relaxed);
        db.set_sink(Box::new(fresh.clone()));
        db.publish();
        assert_eq!(
            fresh.drain(),
            vec![gauge_def(0, "cli.a"), gauge_def(1, "cli.b")]
        );
    }

    // A new sink is given the table in definition order, also when a metric was
    // set while the old sink was away:
    // 1. Define a and b, and publish, so both are on the first sink.
    // 2. Set b, which queues it, and set a fresh sink.
    // 3. Publish, and check that a's definition goes out before b's.
    #[test]
    fn a_new_sink_is_restated_in_definition_order() {
        use std::sync::atomic::Ordering;
        let sink = TestSink::default();
        sink.room.store(usize::MAX, Ordering::Relaxed);
        let mut db = MetricDb::with_sink(ProcId::default(), "cli", Some(Box::new(sink.clone())));
        db.def("a", MetricType::gauge, Unit::count, false, "")
            .unwrap();
        let b = db
            .def("b", MetricType::gauge, Unit::count, false, "")
            .unwrap();
        db.publish();
        sink.drain();
        db.set(b, 5);
        let fresh = TestSink::default();
        fresh.room.store(usize::MAX, Ordering::Relaxed);
        db.set_sink(Box::new(fresh.clone()));
        db.publish();
        let sent = fresh.drain();
        assert_eq!(sent[0], gauge_def(0, "cli.a"));
        assert_eq!(sent[1], gauge_def(1, "cli.b"));
    }
}
