# Copyright (C) 2026 AlgoX2 Corp
#
# License: Apache
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# Target: pylib_ams (custom) -- The Python port of lib_ams: the latency histogram
# Source: py/lib_ams.py
#

"""The part of the C++ lib_ams that a pure Python process needs: the latency
histogram.  Python reaches a gateway over TCP alone, since a lib_ams ring needs
memory fences that pure Python lacks; a Python userproc uses pyx2, which is
lib_x2cli and lib_ams loaded into Python.

A latency histogram, as lib_ams keeps one (cpp/lib_ams/lathist.cpp), holds the
latencies one process times in a compact binary-logarithmic histogram.  The
owner closes a window on its own cadence (Lathist.snapshot), which freezes the
window's quantiles, and reads them as a report.lathist row (Lathist.report).
The buckets and the rounding are lib_ams's, so a Python process and a C++ one
that time the same latencies report the same figures.  lib_ams also publishes
each window as metrics; this copy does not."""

import math

# the quantiles a window freezes, in basis points
_QUANTILE = (5000, 9000, 9900, 9990, 9999)


class LathistReport:
    """The summary of a histogram's last closed window, report::lathist, in
    microseconds.  The quantiles are bucket values, good to the histogram's
    accuracy; the min, max and average are exact."""

    def __init__(self, name, nmsg, min_usec, avg_usec, p50_usec, p90_usec, p99_usec, p999_usec, p9999_usec,
                 max_usec):
        self.name = name
        self.nmsg = nmsg
        self.min_usec = min_usec
        self.avg_usec = avg_usec
        self.p50_usec = p50_usec
        self.p90_usec = p90_usec
        self.p99_usec = p99_usec
        self.p999_usec = p999_usec
        self.p9999_usec = p9999_usec
        self.max_usec = max_usec


class Lathist:
    """A latency histogram, lib_ams::FLathist: its sizing, its live window and
    the summary of its last closed window.  Latencies are in nanoseconds."""

    def __init__(self, name, accuracy=0.05):
        """Make the empty histogram NAME, lat-<kind>, as lib_ams::LathistCreate
        makes it.  ACCURACY is the target relative error: it sets the buckets per
        octave, so finer accuracy costs more buckets.  The histogram tops out
        near 10 s."""
        self.name = name
        self.shift = 9
        self.posbits = 1
        while 1.0 / (1 << (self.posbits + 1)) > accuracy:
            self.posbits += 1
        max_unit = 10_000_000_000 >> self.shift
        noctave = (max_unit.bit_length() - 1) - self.posbits + 1
        self.nbucket = (1 << self.posbits) * (1 + noctave)
        self.buckets = [0] * (self.nbucket + 1)
        self.sum_ns = self.n_sample = self.min_ns = self.max_ns = 0
        self.snap_q = [0] * 5
        self.snap_min = self.snap_max = self.snap_sum = self.snap_n = 0

    def record(self, ns, n=1):
        """Record the latency NS, N times, as lib_ams::RecordLatency does.  N is
        how many messages share the latency."""
        self.buckets[self._bucket(ns >> self.shift)] += n
        self.min_ns = ns if self.n_sample == 0 else min(self.min_ns, ns)
        self.max_ns = max(self.max_ns, ns)
        self.sum_ns += ns * n
        self.n_sample += n

    def snapshot(self):
        """Close the live window, as lib_ams::LathistSnapshot does: freeze its
        quantiles, its exact min and max, its sum and its count, and start an
        empty window.  A window with no samples keeps the last summary."""
        total = self.n_sample
        if total > 0:
            cum = 0
            self.snap_q = [0] * 5
            for i, n in enumerate(self.buckets):
                if n:
                    cum += n
                    for k, q in enumerate(_QUANTILE):
                        if self.snap_q[k] == 0 and cum > total * q // 10000:
                            self.snap_q[k] = _round3sf(self._bucket_value(i))
            self.snap_min, self.snap_max, self.snap_sum, self.snap_n = self.min_ns, self.max_ns, self.sum_ns, total
            self.buckets = [0] * (self.nbucket + 1)
            self.sum_ns = self.n_sample = self.min_ns = self.max_ns = 0

    def report(self):
        """Return the summary of the last closed window, as
        lib_ams::GetLathistReport does."""
        avg = self.snap_sum / self.snap_n / 1000 if self.snap_n else 0.0
        q = [v / 1000 for v in self.snap_q]
        return LathistReport(self.name, self.snap_n, self.snap_min / 1000, avg, q[0], q[1], q[2], q[3], q[4],
                             self.snap_max / 1000)

    def _bucket(self, u):
        """The bucket of latency U, in units of the bottom quantum.  A value below
        1 << posbits has a bucket of its own; above, each octave splits into
        1 << posbits buckets by the bits below the leading one, and a value past
        the top octave falls in the overflow bucket."""
        exact = 1 << self.posbits
        if u < exact:
            return u
        hibits = u.bit_length() - 1 - self.posbits
        return min(exact + (hibits << self.posbits) + ((u >> hibits) - exact), self.nbucket)

    def _bucket_value(self, i):
        """The latency in ns that bucket I stands for: the exact value below
        1 << posbits, the bucket's midpoint within an octave, and the top of the
        last octave for the overflow bucket."""
        exact = 1 << self.posbits
        if i < exact:
            u = i
        elif i >= self.nbucket:
            u = 1 << (self.posbits + (self.nbucket >> self.posbits) - 1)
        else:
            rel = i - exact
            hibits = rel >> self.posbits
            u = ((exact + (rel & (exact - 1))) << hibits) + (1 << hibits) // 2
        return u << self.shift


def _round3sf(v):
    """V rounded to three significant decimal figures, the histogram's
    resolution."""
    if v < 1000:
        return v
    mag = 10.0 ** (math.floor(math.log10(v)) - 2)
    return int(math.floor(v / mag + 0.5) * mag)
