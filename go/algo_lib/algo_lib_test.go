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
// Target: goalgo_lib (custom) -- The Go port of the part of algo_lib that the Go tools share
// Source: go/algo_lib/algo_lib_test.go
//
// How the Go tools read and print ssim.

package algo_lib

import (
	"reflect"
	"testing"
	"time"
)

// Read tuples with quoted values, a repeated name, a value alone, a comment, an
// unterminated quote, C escapes and a bad escape, and check each against what
// algo::Tuple_ReadStrptr reads.
func TestTupleReadsAsCpp(t *testing.T) {
	tup := ReadTuple(`open  wname:w-1  gen:3  istream:/a  istream:'/b c'  text:"x \"y\""`)
	if tup.Head != "open" || tup.Get("wname") != "w-1" || tup.Get("istream") != "/a" ||
		tup.Attrs[3] != (Attr{"istream", "/b c"}) || tup.Get("text") != `x "y"` || tup.Get("none") != "" {
		t.Fatalf("read %+v", tup)
	}
	tup = ReadTuple("  x2bench-1-2 hello  more:Y # a comment:Z")
	if want := []Attr{{"", "hello"}, {"more", "Y"}}; tup.Head != "x2bench-1-2" || !reflect.DeepEqual(tup.Attrs, want) {
		t.Fatalf("read %+v", tup)
	}
	if tup = ReadTuple(`a  b:"open`); tup.Get("b") != "open" {
		t.Fatalf("read %+v", tup)
	}
	if tup = ReadTuple(""); tup.Head != "" || tup.Attrs != nil {
		t.Fatalf("read %+v", tup)
	}
	if tup = ReadTuple(`a  b:"\x41\101\a\v\q"  c:2`); tup.Get("b") != "AA\a\vq" || tup.Get("c") != "2" {
		t.Fatalf("read %+v", tup)
	}
	if tup = ReadTuple(`a  b:"x\xg"  c:2`); tup.Get("c") != "" {
		t.Fatalf("read %+v", tup)
	}
}

// Print values, and check each against what the C++ code prints: an ssim value
// bare or quoted, a uuid, a double as printf %g does, and a local time with its
// nanoseconds and without them.
func TestValuesPrintAsCpp(t *testing.T) {
	ssims := []struct{ v, want string }{
		{"partclose", "partclose"}, {"", `""`}, {"/public/w-%", "/public/w-%"}, {"user:+rw", "user:+rw"},
		{"-dash", "-dash"}, {"Message too large", `"Message too large"`}, {"a\nb", `"a\nb"`},
		{"tab\there", `"tab\there"`}, {"cr\r", `"cr\r"`}, {"bell\a", `"bell\007"`}, {"\x01", `"\001"`},
		{"del\x7f", `"del\177"`}, {"\x1b[0m", `"\033[0m"`}, {`q"uote`, `'q"uote'`}, {"it's", `"it's"`},
		{`both'"`, `"both'\""`}, {`a"b'c'd`, `"a\"b'c'd"`}, {`x"y"z'`, `'x"y"z\''`},
		{`back\slash`, `"back\\slash"`}, {"sp ace", `"sp ace"`}, {"café", `"café"`},
		{"a b", "\"a b\""}, {"\xff", `"\377"`}, {"\xed\xa0\x80", `"\355\240\200"`}, {"\xef\xbf\xbd", "\"\xef\xbf\xbd\""},
	}
	for _, c := range ssims {
		if got := SsimVal(c.v); got != c.want {
			t.Errorf("SsimVal(%q) = %s, want %s", c.v, got, c.want)
		}
	}
	uuid := [16]byte{0x88, 0xa3, 0x62, 0xa7, 0x18, 0xa1, 0xd7, 0x40, 0x70, 0x2f, 0x3a, 0x23, 0xd1, 0xde, 0x1f, 0x8c}
	if got := Uuid(uuid); got != "88a362a7-18a1-d740-702f-3a23d1de1f8c" {
		t.Errorf("Uuid = %s", got)
	}
	if got := Uuid([16]byte{}); got != "00000000-0000-0000-0000-000000000000" {
		t.Errorf("Uuid of zeros = %s", got)
	}
	// algo::Uuid_ReadStrptrMaybe takes a dash before any pair and refuses a
	// dash inside a pair, a short text and text past the last pair
	for _, c := range []struct {
		text string
		ok   bool
	}{
		{"88a362a7-18a1-d740-702f-3a23d1de1f8c", true}, {"88A362A718A1D740702F3A23D1DE1F8C", true},
		{"-88a362a7-18a1-d740-702f-3a23d1de1f8c", true}, {"8-8a362a7-18a1-d740-702f-3a23d1de1f8c", false},
		{"88a362a7-18a1-d740-702f-3a23d1de1f8", false}, {"88a362a7-18a1-d740-702f-3a23d1de1f8c-", false},
		{"88a362a7-18a1-d740-702f-3a23d1de1f8c00", false}, {"", false}, {"zz", false},
	} {
		got, ok := ReadUuid(c.text)
		if ok != c.ok || (ok && got != uuid) {
			t.Errorf("ReadUuid(%q) = %x %v", c.text, got, ok)
		}
	}
	if got := Keyval("gw", "a b"); got != `  gw:"a b"` {
		t.Errorf("Keyval = %s", got)
	}
	doubles := []struct {
		v    float64
		want string
	}{
		{0, "0"}, {6.7e-07, "6.7e-07"}, {1234.5678, "1234.57"}, {123456, "123456"}, {1234567, "1.23457e+06"},
		{0.0001, "0.0001"}, {1.234e-05, "1.234e-05"}, {100, "100"}, {2.5, "2.5"}, {1e21, "1e+21"}, {9.9999996, "10"},
	}
	for _, c := range doubles {
		if got := Double(c.v); got != c.want {
			t.Errorf("Double(%v) = %q, want %q", c.v, got, c.want)
		}
	}
	withns := time.Date(2026, 10, 25, 17, 7, 47, 618956280, time.Local)
	if got := UnTime(withns); got != "2026-10-25T17:07:47.61895628"+withns.Format("-07:00") {
		t.Errorf("UnTime with nanoseconds = %q", got)
	}
	whole := time.Date(2026, 1, 2, 3, 4, 5, 0, time.Local)
	if got := UnTime(whole); got != "2026-01-02T03:04:05"+whole.Format("-07:00") {
		t.Errorf("UnTime on the second = %q", got)
	}
	if got := UnTime(time.Unix(0, 0)) + UnTime(time.Time{}); got != "" {
		t.Errorf("UnTime of the zero time = %q", got)
	}
	// every time carries the offset in force, as algo::UnTime_Print prints it,
	// both passes of 01:30 on the night the clocks go back included
	ny, err := time.LoadLocation("America/New_York")
	if err != nil {
		t.Fatalf("load zone: %v", err)
	}
	first := time.Unix(1793511000, 0).In(ny)
	for _, c := range []struct {
		t    time.Time
		want string
	}{
		{first.Add(-time.Hour), "2026-11-01T00:30:00-04:00"},
		{first, "2026-11-01T01:30:00-04:00"},
		{first.Add(time.Hour), "2026-11-01T01:30:00-05:00"},
		{first.Add(2 * time.Hour), "2026-11-01T02:30:00-05:00"},
		{time.Unix(1772955000, 0).In(ny), "2026-03-08T03:30:00-04:00"},
	} {
		if got := UnTime(c.t); got != c.want {
			t.Errorf("UnTime(%d) = %q, want %q", c.t.Unix(), got, c.want)
		}
	}
}
