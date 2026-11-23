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
// Source: rs/lib_ams/src/lathist.rs
//

//! A latency histogram, as lib_ams keeps one (cpp/lib_ams/lathist.cpp): the
//! latencies one process times, in a compact binary-logarithmic histogram.  The
//! owner closes a window on its own cadence ([`Lathist::snapshot`]), which
//! freezes the window's quantiles, and reads them as a report.lathist row
//! ([`Lathist::report`]).  The buckets and the rounding are lib_ams's, so a
//! Rust process and a C++ one that time the same latencies report the same
//! figures.  lib_ams also publishes each window as metrics; this copy does not.

/// A latency histogram, lib_ams::FLathist: its sizing, its live window and the
/// summary of its last closed window.  Latencies are in nanoseconds.
#[derive(Clone, Debug)]
pub struct Lathist {
    pub name: String,
    /// The bottom quantum is 1 << shift ns.
    shift: u32,
    /// Each binary octave holds 1 << posbits buckets.
    posbits: u32,
    /// The normal buckets; bucket nbucket is the overflow bucket.
    nbucket: usize,
    buckets: Vec<u64>,
    sum_ns: u64,
    n_sample: u64,
    min_ns: u64,
    max_ns: u64,
    /// The last closed window: p50, p90, p99, p99.9 and p99.99.
    snap_q: [u64; 5],
    snap_min: u64,
    snap_max: u64,
    snap_sum: u64,
    snap_n: u64,
}

/// The summary of a histogram's last closed window, report::lathist, in
/// microseconds.  The quantiles are bucket values, good to the histogram's
/// accuracy; the min, max and average are exact.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct LathistReport {
    pub name: String,
    pub nmsg: u64,
    pub min_usec: f64,
    pub avg_usec: f64,
    pub p50_usec: f64,
    pub p90_usec: f64,
    pub p99_usec: f64,
    pub p999_usec: f64,
    pub p9999_usec: f64,
    pub max_usec: f64,
}

impl Default for Lathist {
    /// Returns an unnamed histogram at lib_ams's default accuracy, 5%.
    fn default() -> Lathist {
        Lathist::new("", 0.05)
    }
}

/// The quantiles a window freezes, in basis points.
const QUANTILE: [u64; 5] = [5000, 9000, 9900, 9990, 9999];

impl Lathist {
    /// Returns the empty histogram NAME, lat-<kind>, as lib_ams::LathistCreate
    /// makes it.  ACCURACY is the target relative error, 0.05 in lib_ams by
    /// default: it sets the buckets per octave, so finer accuracy costs more
    /// buckets.  The histogram tops out near 10 s.
    pub fn new(name: &str, accuracy: f64) -> Lathist {
        let shift = 9;
        let mut posbits = 1;
        while 1.0 / f64::from(1u32 << (posbits + 1)) > accuracy {
            posbits += 1;
        }
        let max_unit = 10_000_000_000u64 >> shift;
        let noctave = (63 - max_unit.leading_zeros()) - posbits + 1;
        let nbucket = (1usize << posbits) * (1 + noctave as usize);
        Lathist {
            name: name.to_string(),
            shift,
            posbits,
            nbucket,
            buckets: vec![0; nbucket + 1],
            sum_ns: 0,
            n_sample: 0,
            min_ns: 0,
            max_ns: 0,
            snap_q: [0; 5],
            snap_min: 0,
            snap_max: 0,
            snap_sum: 0,
            snap_n: 0,
        }
    }

    /// Returns the latencies the live window holds.
    pub fn n_sample(&self) -> u64 {
        self.n_sample
    }

    /// Records the latency NS, N times, as lib_ams::RecordLatency does.  N is how
    /// many messages share the latency, as the messages of one record share its
    /// delivery.
    pub fn record(&mut self, ns: u64, n: u32) {
        let i = self.bucket(ns >> self.shift);
        self.buckets[i] += u64::from(n);
        self.min_ns = if self.n_sample == 0 {
            ns
        } else {
            self.min_ns.min(ns)
        };
        self.max_ns = self.max_ns.max(ns);
        self.sum_ns += ns * u64::from(n);
        self.n_sample += u64::from(n);
    }

    /// Closes the live window, as lib_ams::LathistSnapshot does: freezes its
    /// quantiles, its exact min and max, its sum and its count, and starts an
    /// empty window.  A window with no samples keeps the last summary.
    pub fn snapshot(&mut self) {
        let total = self.n_sample;
        if total > 0 {
            let mut cum = 0;
            let mut snap_q = [0; 5];
            for (i, &n) in self.buckets.iter().enumerate().filter(|(_, n)| **n != 0) {
                cum += n;
                for (q, snap) in QUANTILE.iter().zip(snap_q.iter_mut()) {
                    if *snap == 0 && cum > total * q / 10000 {
                        *snap = round3sf(self.bucket_value(i));
                    }
                }
            }
            self.snap_q = snap_q;
            self.snap_min = self.min_ns;
            self.snap_max = self.max_ns;
            self.snap_sum = self.sum_ns;
            self.snap_n = total;
            self.buckets.fill(0);
            self.sum_ns = 0;
            self.n_sample = 0;
            self.min_ns = 0;
            self.max_ns = 0;
        }
    }

    /// Returns the summary of the last closed window, as
    /// lib_ams::GetLathistReport does.
    pub fn report(&self) -> LathistReport {
        let usec = |ns: u64| ns as f64 / 1000.0;
        let avg_usec = if self.snap_n > 0 {
            self.snap_sum as f64 / self.snap_n as f64 / 1000.0
        } else {
            0.0
        };
        LathistReport {
            name: self.name.clone(),
            nmsg: self.snap_n,
            min_usec: usec(self.snap_min),
            avg_usec,
            p50_usec: usec(self.snap_q[0]),
            p90_usec: usec(self.snap_q[1]),
            p99_usec: usec(self.snap_q[2]),
            p999_usec: usec(self.snap_q[3]),
            p9999_usec: usec(self.snap_q[4]),
            max_usec: usec(self.snap_max),
        }
    }

    /// Returns the bucket of latency U, in units of the bottom quantum.  A value
    /// below 1 << posbits has a bucket of its own; above, each octave splits into
    /// 1 << posbits buckets by the bits below the leading one, and a value past
    /// the top octave falls in the overflow bucket.
    fn bucket(&self, u: u64) -> usize {
        let exact = 1u64 << self.posbits;
        if u < exact {
            u as usize
        } else {
            let hibits = 63 - u.leading_zeros() - self.posbits;
            let normal = exact as usize
                + ((hibits as usize) << self.posbits)
                + ((u >> hibits) - exact) as usize;
            normal.min(self.nbucket)
        }
    }

    /// Returns the latency in ns that bucket I stands for: the exact value below
    /// 1 << posbits, the bucket's midpoint within an octave, and the top of the
    /// last octave for the overflow bucket.
    fn bucket_value(&self, i: usize) -> u64 {
        let exact = 1usize << self.posbits;
        let u = if i < exact {
            i as u64
        } else if i >= self.nbucket {
            let noctave = (self.nbucket >> self.posbits) as u32 - 1;
            1u64 << (self.posbits + noctave)
        } else {
            let rel = i - exact;
            let hibits = (rel >> self.posbits) as u32;
            let lo = ((exact + (rel & (exact - 1))) as u64) << hibits;
            lo + (1u64 << hibits) / 2
        };
        u << self.shift
    }
}

/// Returns V rounded to three significant decimal figures, the histogram's
/// resolution.
fn round3sf(v: u64) -> u64 {
    let mut ret = v;
    if v >= 1000 {
        let mag = 10f64.powf((v as f64).log10().floor() - 2.0);
        ret = ((v as f64 / mag + 0.5).floor() * mag) as u64;
    }
    ret
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Time 1000 latencies of 100 us and 10 of 1 ms in one window, and check the
    /// figures lib_ams's buckets and rounding give: 100 us at the median, 999 us
    /// past p99, the exact min, max and average.  Then close an empty window
    /// and check that the summary stays.
    #[test]
    fn quantiles_read_as_lib_ams() {
        let mut lat = Lathist::new("lat-test", 0.05);
        lat.record(100_000, 1000);
        lat.record(1_000_000, 10);
        assert_eq!(lat.n_sample(), 1010);
        lat.snapshot();
        let rep = lat.report();
        assert_eq!(rep.nmsg, 1010);
        assert_eq!(rep.p50_usec, 100.0);
        assert_eq!(rep.p90_usec, 100.0);
        assert_eq!(rep.p999_usec, 999.0);
        assert_eq!((rep.min_usec, rep.max_usec), (100.0, 1000.0));
        assert!((rep.avg_usec - 108.91).abs() < 0.01, "{}", rep.avg_usec);
        lat.snapshot();
        assert_eq!(lat.report(), rep);
        assert_eq!(lat.n_sample(), 0);
    }
}
