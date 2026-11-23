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
// Source: go/lib_ams/lathist_test.go
//
// What a latency histogram reports.

package lib_ams

import (
	"math"
	"testing"
)

// Time 1000 latencies of 100 us and 10 of 1 ms in one window, and check the
// figures lib_ams's buckets and rounding give: 100 us at the median, 999 us past
// p99, the exact min, max and average.  Then close an empty window and check
// that the summary stays.
func TestLathistReadsAsLibAms(t *testing.T) {
	lat := NewLathist("lat-test", 0.05)
	lat.Record(100_000, 1000)
	lat.Record(1_000_000, 10)
	if lat.NSample() != 1010 {
		t.Fatalf("n %d", lat.NSample())
	}
	lat.Snapshot()
	rep := lat.Report()
	if rep.Nmsg != 1010 || rep.P50Usec != 100 || rep.P90Usec != 100 || rep.P999Usec != 999 ||
		rep.MinUsec != 100 || rep.MaxUsec != 1000 || math.Abs(rep.AvgUsec-108.91) > 0.01 {
		t.Fatalf("report %+v", rep)
	}
	lat.Snapshot()
	if lat.Report() != rep || lat.NSample() != 0 {
		t.Fatalf("an empty window moved the summary: %+v", lat.Report())
	}
}
