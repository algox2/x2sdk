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
// Source: go/x2/rec_test.go
//
// The messages of a delivered record: each one's position and times.

package x2

import (
	"testing"

	"algox2/go/gen/algo"
	x2gen "algox2/go/gen/x2"
)

// encodeMsg returns MSG's frame.
func encodeMsg(msg interface {
	Size() int
	Encode([]byte) int
}) []byte {
	buf := make([]byte, msg.Size())
	msg.Encode(buf)
	return buf
}

// TestMessageEventTime encodes a keyed message dated 7, a bare one and a dated one
// that is not keyed, and checks that eventTime gives 7, the fallback 1000 and 9.
func TestMessageEventTime(t *testing.T) {
	raw := RawRecord([]byte("a"))
	dated := encodeMsg(&x2gen.EventTimeMsg{EventTime: algo.UnTime{Value: 7}, Payload: raw})
	keyed := encodeMsg(&x2gen.KeyedMsg{Key: []byte("k"), Payload: dated})
	bare := encodeMsg(&x2gen.EventTimeMsg{EventTime: algo.UnTime{Value: 9}, Payload: raw})
	got := []int64{eventTime(keyed, 1000), eventTime(raw, 1000), eventTime(bare, 1000)}
	want := []int64{7, 1000, 9}
	for i := range want {
		if got[i] != want[i] {
			t.Fatalf("event times: got %v, want %v", got, want)
		}
	}
}
