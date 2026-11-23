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
// Target: golib_x2cli (custom) -- The Go client of X2: the x2cli library, its loop, its tools and its tests
// Source: go/internal/x2tool/refusal_test.go
//

package x2tool

import (
	"testing"

	x2gen "algox2/go/gen/x2"
	"algox2/go/x2"
)

// streamId returns the id of PART, STREAM and LANE, each all ones for an
// absent axis.
func streamId(part, stream, lane uint64) x2gen.StreamId {
	return x2gen.StreamId{Value: part<<52 | stream<<10 | lane}
}

// Print ids with each axis present or absent, and check the Dewey form the C++
// code prints.
func TestStreamIdString(t *testing.T) {
	const p, s, l = 1<<12 - 1, 1<<42 - 1, 1<<10 - 1
	for _, c := range []struct {
		id   x2gen.StreamId
		want string
	}{
		{streamId(p, s, l), "x"},
		{streamId(1, 9, 0), "1.9.0"},
		{streamId(2, s, 3), "2.x.3"},
		{streamId(p, 7, l), "x.7"},
		{streamId(4, s, l), "4"},
	} {
		if got := StreamIdString(c.id); got != c.want {
			t.Errorf("StreamIdString(%#x) = %q, want %q", c.id.Value, got, c.want)
		}
	}
}

// Format a rejected record, a gateway close and a gateway error, and check each
// line against the one the C++ x2write prints.
func TestRefusalLines(t *testing.T) {
	rej := &x2gen.UARejectedMsg{StreamId: streamId(1, 9, 0), Reason: x2gen.Reason{Value: x2gen.Reason_Message_too_large}}
	for _, c := range []struct{ got, want string }{
		{RejectLine("x2write", x2.Rejected{UARejectedMsg: rej}), "x2write.reject  stream_id:1.9.0  seq:0  reason:\"Message too large\"  comment:\"publish rejected; not recoverable\""},
		{StreamClosedLine("x2write", streamId(1, 9, 1<<10-1), x2gen.Closereason_partclose), "x2write.stream_closed  stream_id:1.9  reason:partclose"},
		{GwErrorLine("x2write", x2gen.Reason_Bad_stream_name, []byte("/public/w-%")), "x2write.gw_error  reason:\"Bad stream name\"  text:/public/w-%"},
	} {
		if c.got != c.want {
			t.Errorf("got %q, want %q", c.got, c.want)
		}
	}
}
