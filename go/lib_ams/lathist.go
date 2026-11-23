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
// Target: golib_ams (custom) -- The Go port of lib_ams: the ring pair of a native-api userproc
// Source: go/lib_ams/lathist.go
//

// Package lib_ams is the part of the C++ lib_ams that a Go process needs.  A
// native-api userproc reaches its gateway over the pair of lib_ams rings that
// x2sup names in its -proc: argument (ShmPair, ParseProcSpec), and a process
// that times latencies keeps them in a Lathist, whose quantiles read as
// lib_ams's do.  Every shared-memory access of a Go process goes through this
// package.
//
// A latency histogram, as lib_ams keeps one (cpp/lib_ams/lathist.cpp), holds
// the latencies one process times in a compact binary-logarithmic histogram.
// The owner closes a window on its own cadence (Snapshot), which freezes the
// window's quantiles, and reads them as a report.lathist row (Report).  The
// buckets and the rounding are lib_ams's, so a Go process and a C++ one that
// time the same latencies report the same figures.  lib_ams also publishes each
// window as metrics; this copy does not.
package lib_ams

import (
	"math"
	"math/bits"
)

// Lathist is a latency histogram, lib_ams::FLathist: its sizing, its live
// window and the summary of its last closed window.  Latencies are in
// nanoseconds.
type Lathist struct {
	Name    string
	shift   uint // the bottom quantum is 1<<shift ns
	posbits uint // each binary octave holds 1<<posbits buckets
	nbucket int  // the normal buckets; bucket nbucket is the overflow bucket
	buckets []uint64
	sumNs   uint64
	nSample uint64
	minNs   uint64
	maxNs   uint64
	// the last closed window: p50, p90, p99, p99.9 and p99.99, the exact min
	// and max, the sum and the count
	snapQ   [5]uint64
	snapMin uint64
	snapMax uint64
	snapSum uint64
	snapN   uint64
}

// LathistReport is the summary of a histogram's last closed window,
// report::lathist, in microseconds.  The quantiles are bucket values, good to
// the histogram's accuracy; the min, max and average are exact.
type LathistReport struct {
	Name      string
	Nmsg      uint64
	MinUsec   float64
	AvgUsec   float64
	P50Usec   float64
	P90Usec   float64
	P99Usec   float64
	P999Usec  float64
	P9999Usec float64
	MaxUsec   float64
}

// quantile holds the quantiles a window freezes, in basis points.
var quantile = [5]uint64{5000, 9000, 9900, 9990, 9999}

// NewLathist returns the empty histogram NAME, lat-<kind>, as
// lib_ams::LathistCreate makes it.  ACCURACY is the target relative error, 0.05
// in lib_ams by default: it sets the buckets per octave, so finer accuracy costs
// more buckets.  The histogram tops out near 10 s.
func NewLathist(name string, accuracy float64) *Lathist {
	const shift = 9
	posbits := uint(1)
	for 1/float64(uint64(1)<<(posbits+1)) > accuracy {
		posbits++
	}
	maxUnit := uint64(10_000_000_000) >> shift
	noctave := uint(63-bits.LeadingZeros64(maxUnit)) - posbits + 1
	nbucket := (1 << posbits) * int(1+noctave)
	return &Lathist{Name: name, shift: shift, posbits: posbits, nbucket: nbucket, buckets: make([]uint64, nbucket+1)}
}

// NSample returns the latencies the live window holds.
func (h *Lathist) NSample() uint64 {
	return h.nSample
}

// Record records the latency NS, N times, as lib_ams::RecordLatency does.  N is
// how many messages share the latency, as the messages of one record share its
// delivery.
func (h *Lathist) Record(ns uint64, n uint32) {
	h.buckets[h.bucket(ns>>h.shift)] += uint64(n)
	if h.nSample == 0 {
		h.minNs = ns
	}
	h.minNs = min(h.minNs, ns)
	h.maxNs = max(h.maxNs, ns)
	h.sumNs += ns * uint64(n)
	h.nSample += uint64(n)
}

// Snapshot closes the live window, as lib_ams::LathistSnapshot does: it freezes
// the window's quantiles, its exact min and max, its sum and its count, and
// starts an empty window.  A window with no samples keeps the last summary.
func (h *Lathist) Snapshot() {
	total := h.nSample
	if total > 0 {
		cum := uint64(0)
		h.snapQ = [5]uint64{}
		for i, n := range h.buckets {
			cum += n
			for k, q := range quantile {
				if n != 0 && h.snapQ[k] == 0 && cum > total*q/10000 {
					h.snapQ[k] = round3sf(h.bucketValue(i))
				}
			}
		}
		h.snapMin, h.snapMax, h.snapSum, h.snapN = h.minNs, h.maxNs, h.sumNs, total
		clear(h.buckets)
		h.sumNs, h.nSample, h.minNs, h.maxNs = 0, 0, 0, 0
	}
}

// Report returns the summary of the last closed window, as
// lib_ams::GetLathistReport does.
func (h *Lathist) Report() LathistReport {
	usec := func(ns uint64) float64 { return float64(ns) / 1000 }
	avg := 0.0
	if h.snapN > 0 {
		avg = float64(h.snapSum) / float64(h.snapN) / 1000
	}
	return LathistReport{Name: h.Name, Nmsg: h.snapN, MinUsec: usec(h.snapMin), AvgUsec: avg,
		P50Usec: usec(h.snapQ[0]), P90Usec: usec(h.snapQ[1]), P99Usec: usec(h.snapQ[2]),
		P999Usec: usec(h.snapQ[3]), P9999Usec: usec(h.snapQ[4]), MaxUsec: usec(h.snapMax)}
}

// bucket returns the bucket of latency U, in units of the bottom quantum.  A
// value below 1<<posbits has a bucket of its own; above, each octave splits into
// 1<<posbits buckets by the bits below the leading one, and a value past the top
// octave falls in the overflow bucket.
func (h *Lathist) bucket(u uint64) int {
	exact := uint64(1) << h.posbits
	if u < exact {
		return int(u)
	}
	hibits := uint(63-bits.LeadingZeros64(u)) - h.posbits
	normal := int(exact) + int(hibits)<<h.posbits + int((u>>hibits)-exact)
	return min(normal, h.nbucket)
}

// bucketValue returns the latency in ns that bucket I stands for: the exact
// value below 1<<posbits, the bucket's midpoint within an octave, and the top of
// the last octave for the overflow bucket.
func (h *Lathist) bucketValue(i int) uint64 {
	exact := 1 << h.posbits
	var u uint64
	switch {
	case i < exact:
		u = uint64(i)
	case i >= h.nbucket:
		u = uint64(1) << (h.posbits + uint(h.nbucket>>h.posbits) - 1)
	default:
		rel := i - exact
		hibits := uint(rel >> h.posbits)
		u = uint64(exact+rel&(exact-1))<<hibits + (uint64(1)<<hibits)/2
	}
	return u << h.shift
}

// round3sf returns V rounded to three significant decimal figures, the
// histogram's resolution.
func round3sf(v uint64) uint64 {
	if v < 1000 {
		return v
	}
	mag := math.Pow(10, math.Floor(math.Log10(float64(v)))-2)
	return uint64(math.Floor(float64(v)/mag+0.5) * mag)
}
