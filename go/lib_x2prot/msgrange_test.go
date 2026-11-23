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
// Target: golib_x2prot (custom) -- The Go port of lib_x2prot: schema ids, openacr layouts, stream addresses and key parts
// Source: go/lib_x2prot/msgrange_test.go
//
// The C++ unit tests of cpp/lib_x2prot/msgrange.cpp, replayed case for case:
// unittest_lib_x2prot_KeyAddr, unittest_lib_x2prot_KeyAddrRange and
// unittest_lib_x2prot_KeyHistWindow in cpp/atf_unit/lib_x2prot.cpp, and
// unittest_lib_x2cli_MsgrangeParse in cpp/atf_unit/lib_x2cli.cpp.

package lib_x2prot

import (
	"math"
	"strings"
	"testing"

	"algox2/go/gen/x2"
)

// yn returns B as the C++ tests print a bool: Y or N.
func yn(b bool) string {
	if b {
		return "Y"
	}
	return "N"
}

// keyAddrResult returns the address SPEC parsed by SplitKeyAddr, printed as
// the C++ KeyAddrResult prints it: ok, name, range and the key part.
func keyAddrResult(spec string) string {
	name, rng, ks, ok := SplitKeyAddr(spec)
	return "ok:" + yn(ok) + " name:" + name + " range:" + rng +
		" keyed:" + yn(ks.Keyed) + " index:" + ks.Index + " beg:" + ks.Beg +
		" prefix:" + yn(ks.Prefix) + " end:" + ks.End + " range:" + yn(ks.Range)
}

// mustSplit returns the name and key part of SPEC, and fails the test when
// SplitKeyAddr refuses SPEC.
func mustSplit(t *testing.T, spec string) (string, x2.Keyspec) {
	t.Helper()
	name, _, ks, ok := SplitKeyAddr(spec)
	if !ok {
		t.Fatalf("SplitKeyAddr(%q) refused the address", spec)
	}
	return name, ks
}

// Split stream addresses with SplitKeyAddr, and print them back with
// KeyAddrStr:
// 1. Split addresses with a key, a prefix, a key range, a declared index, a
// position range ahead of the key part and a history window after it.
// 2. Check that a bracket holds one key up to its first `]`, so `..`, `@` and
// `:` inside it belong to the key.
// 3. Check that a bracket ending in `%` and an empty bracket are prefixes, and
// that `%` and two hex digits decode to one byte, a zero byte included.
// 4. Check that an unclosed bracket, junk after the last bracket, a bad escape
// and a prefix around `..` are malformed.
// 5. Check that KeyAddrStr encodes `%`, `]` and control bytes, closes a prefix
// with `%`, and writes the prefix of every key as `[]`.
// 6. Check that KeyFollowQ holds for the window `..` and for no other.
func TestKeyAddr(t *testing.T) {
	cases := []struct {
		spec string
		want string
	}{
		{"/public/kv", "ok:Y name:/public/kv range: keyed:N index: beg: prefix:N end: range:N"},
		{"/public/kv@5..9", "ok:Y name:/public/kv range:5..9 keyed:N index: beg: prefix:N end: range:N"},
		{"/public/kv[orders:1]", "ok:Y name:/public/kv range: keyed:Y index: beg:orders:1 prefix:N end: range:N"},
		{"/public/kv[]", "ok:Y name:/public/kv range: keyed:Y index: beg: prefix:Y end: range:N"},
		{"/public/kv[a..x]..[b]", "ok:Y name:/public/kv range: keyed:Y index: beg:a..x prefix:N end:b range:Y"},
		{"/public/kv[a]..", "ok:Y name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:Y"},
		{"/public/kv[]..[b]", "ok:Y name:/public/kv range: keyed:Y index: beg: prefix:N end:b range:Y"},
		{"/fraud/tx:card[5]..[9]", "ok:Y name:/fraud/tx range: keyed:Y index:card beg:5 prefix:N end:9 range:Y"},
		{"/sys/cmd[x2db.acl:/cut@all]", "ok:Y name:/sys/cmd range: keyed:Y index: beg:x2db.acl:/cut@all prefix:N end: range:N"},
		{"/sys/cmd@..eof[x2db.path:]", "ok:Y name:/sys/cmd range:..eof keyed:Y index: beg:x2db.path: prefix:N end: range:N"},
		{"/public/kv[a", "ok:N name:/public/kv range: keyed:N index: beg: prefix:N end: range:N"},
		{"/public/kv[a]x", "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N"},
		{"/public/kv[a]..[b]x", "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:Y"},
		{"/fraud/tx:card", "ok:N name:/fraud/tx range: keyed:N index:card beg: prefix:N end: range:N"},
		{"/sys/cmd[x2db.%]", "ok:Y name:/sys/cmd range: keyed:Y index: beg:x2db. prefix:Y end: range:N"},
		{"/sys/cmd:kv[x2db.x2node:%]", "ok:Y name:/sys/cmd range: keyed:Y index:kv beg:x2db.x2node: prefix:Y end: range:N"},
		{"/public/kv[%]", "ok:Y name:/public/kv range: keyed:Y index: beg: prefix:Y end: range:N"},
		{"/public/kv[a%25b]", "ok:Y name:/public/kv range: keyed:Y index: beg:a%b prefix:N end: range:N"},
		{"/public/kv[a%5Db]", "ok:Y name:/public/kv range: keyed:Y index: beg:a]b prefix:N end: range:N"},
		{"/public/kv[a%5db%]", "ok:Y name:/public/kv range: keyed:Y index: beg:a]b prefix:Y end: range:N"},
		{"/public/kv[a%5]", "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N"},
		{"/public/kv[a%zz]", "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N"},
		{"/public/kv[a%]..[b]", "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:Y end: range:Y"},
		{"/public/kv[a]..[b%]", "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end:b range:Y"},
	}
	for _, c := range cases {
		if got := keyAddrResult(c.spec); got != c.want {
			t.Errorf("SplitKeyAddr(%q)\n got  %s\n want %s", c.spec, got, c.want)
		}
	}
	name, ks := mustSplit(t, "/fraud/tx:card[5]..[9]")
	if got := KeyAddrStr(name, &ks); got != "/fraud/tx:card[5]..[9]" {
		t.Errorf("KeyAddrStr = %q", got)
	}
	// an @ after one key names positions of that key's history
	name, ks = mustSplit(t, "/public/kv[a@b]@-10..")
	if !ks.Hist || ks.Histrange != "-10.." || ks.Beg != "a@b" {
		t.Errorf("SplitKeyAddr(/public/kv[a@b]@-10..) = %+v", ks)
	}
	if got := KeyAddrStr(name, &ks); got != "/public/kv[a@b]@-10.." {
		t.Errorf("KeyAddrStr = %q", got)
	}
	// and after an id of a named index, positions of that id's records
	name, ks = mustSplit(t, "/public/users:all[5]@-3..")
	if !ks.Hist || ks.Index != "all" || ks.Beg != "5" || ks.Histrange != "-3.." {
		t.Errorf("SplitKeyAddr(/public/users:all[5]@-3..) = %+v", ks)
	}
	if got := KeyAddrStr(name, &ks); got != "/public/users:all[5]@-3.." {
		t.Errorf("KeyAddrStr = %q", got)
	}
	if got, want := keyAddrResult("/public/users:all[5]..[9]@-3.."), "ok:N name:/public/users range: keyed:Y index:all beg:5 prefix:N end: range:Y"; got != want {
		t.Errorf("SplitKeyAddr(/public/users:all[5]..[9]@-3..)\n got  %s\n want %s", got, want)
	}
	// a prefix takes a history window too, and prints back with its %
	name, ks = mustSplit(t, "/sys/cmd[x2db.x2node:%]@-1..")
	if !ks.Hist || !ks.Prefix {
		t.Errorf("SplitKeyAddr(/sys/cmd[x2db.x2node:%%]@-1..) = %+v", ks)
	}
	if got := KeyAddrStr(name, &ks); got != "/sys/cmd[x2db.x2node:%]@-1.." {
		t.Errorf("KeyAddrStr = %q", got)
	}
	name, ks = mustSplit(t, "/public/kv[%]")
	if got := KeyAddrStr(name, &ks); got != "/public/kv[]" {
		t.Errorf("KeyAddrStr = %q", got)
	}
	name, ks = mustSplit(t, "/public/kv[a%25b%5D]..[c%5d]")
	if got := KeyAddrStr(name, &ks); got != "/public/kv[a%25b%5D]..[c%5D]" {
		t.Errorf("KeyAddrStr = %q", got)
	}
	ks = x2.Keyspec{Keyed: true, Beg: "a\x01b"}
	if got := KeyAddrStr("/public/kv", &ks); got != "/public/kv[a%01b]" {
		t.Errorf("KeyAddrStr = %q", got)
	}
	// a binary key, zero bytes included, decodes whole and prints back
	_, ks = mustSplit(t, "/public/kv[%00%01%00%0Eg%00]")
	if ks.Beg != "\x00\x01\x00\x0eg\x00" {
		t.Errorf("the binary key decodes to %q", ks.Beg)
	}
	if got := KeyAddrStr("/public/kv", &ks); got != "/public/kv[%00%01%00%0Eg%00]" {
		t.Errorf("KeyAddrStr = %q", got)
	}
	// the window .. follows; every other window, and none, reads once
	follow := []struct {
		spec string
		want bool
	}{
		{"/sys/cmd[x2db.x2node:%]@..", true},
		{"/public/kv[a]@..", true},
		{"/public/kv[a]@-1..", false},
		{"/public/kv[a]@..eof", false},
		{"/public/kv[a]@", false},
		{"/public/kv[a]", false},
	}
	for _, c := range follow {
		_, ks = mustSplit(t, c.spec)
		if got := KeyFollowQ(&ks); got != c.want {
			t.Errorf("KeyFollowQ(%q) = %v", c.spec, got)
		}
	}
}

// Build key addresses with MakeKeyAddr, and split stream addresses with
// SplitStreamSpec, and check each against what the C++ functions return for the
// same arguments.  The C++ unit tests call neither function, so the cases below
// are read off cpp/lib_x2prot/msgrange.cpp and its callers:
// 1. Build the prefix of every key, a prefix that holds a `%`, and one key,
// each with and without a follow, and check the address of each.
// 2. Split an address with two `@`, one with none and one that ends in `@`, and
// check that the split falls at the first `@`.
func TestMakeKeyAddr(t *testing.T) {
	cases := []struct {
		path, key      string
		prefix, follow bool
		want           string
	}{
		{"/sys/cmd", "", true, false, "/sys/cmd[]"},
		{"/sys/cmd", "", true, true, "/sys/cmd[]@.."},
		{"/rex/req", "x2db.%", true, true, "/rex/req[x2db.%25%]@.."},
		{"/public/kv", "a]b", false, false, "/public/kv[a%5Db]"},
		{"/public/kv", "a", false, true, "/public/kv[a]@.."},
	}
	for _, c := range cases {
		if got := MakeKeyAddr(c.path, c.key, c.prefix, c.follow); got != c.want {
			t.Errorf("MakeKeyAddr(%q, %q, %v, %v) = %q, want %q", c.path, c.key, c.prefix, c.follow, got, c.want)
		}
	}
	splits := []struct{ in, name, rng string }{
		{"/a@1..2@x", "/a", "1..2@x"},
		{"/a", "/a", ""},
		{"/a@", "/a", ""},
	}
	for _, c := range splits {
		if name, rng := SplitStreamSpec(c.in); name != c.name || rng != c.rng {
			t.Errorf("SplitStreamSpec(%q) = %q %q", c.in, name, rng)
		}
	}
}

// keyAddrRangeResult returns the key range that a reader asks for at the
// address SPEC, printed as the C++ KeyAddrRangeResult prints it: beg:<key>
// end:<key> range:<bool>, with a zero byte in the end key shown as \0.
func keyAddrRangeResult(t *testing.T, spec string) string {
	t.Helper()
	_, ks := mustSplit(t, spec)
	KeyAddrRange(&ks)
	return "beg:" + ks.Beg + " end:" + strings.ReplaceAll(ks.End, "\x00", `\0`) + " range:" + yn(ks.Range)
}

// Turn key addresses into the key ranges a reader asks for, and check that:
// 1. One key is a range whose two ends are that key, for a declared index's id
// as for a key string, since only the committer knows which rule the index
// reads it by.
// 2. A prefix is the range from the prefix to the first key past it, and the
// empty prefix the open range of every key.
// 3. A key's history, an id's or a prefix's included, stays a history read.
// 4. KeyPrefixEnd drops trailing 0xff bytes, and a prefix of 0xff bytes alone
// has an open end.
// 5. KeyRangePrefix gives back the prefix of a prefix read's range, the common
// prefix of a range inside one prefix, and the empty prefix for a range whose
// keys share none or whose end is open.
func TestKeyAddrRange(t *testing.T) {
	cases := []struct {
		spec string
		want string
	}{
		{"/fraud/tx:card[5]", "beg:5 end:5 range:Y"},
		{"/fraud/tx:card[]", "beg: end: range:Y"},
		{"/fraud/tx:card[5]..[9]", "beg:5 end:9 range:Y"},
		{"/public/kv[]", "beg: end: range:Y"},
		{"/public/kv[a]", "beg:a end:a range:Y"},
		{"/public/kv[a]..[m]", "beg:a end:m range:Y"},
		{"/public/kv[a]@-2..", "beg:a end: range:N"},
		{"/fraud/tx:card[5]@-2..", "beg:5 end: range:N"},
		{"/public/kv[ab%]", "beg:ab end:ac range:Y"},
		{"/public/kv[%]", "beg: end: range:Y"},
		{"/public/kv[ab%]@-1..", "beg:ab end: range:N"},
	}
	for _, c := range cases {
		if got := keyAddrRangeResult(t, c.spec); got != c.want {
			t.Errorf("KeyAddrRange(%q) = %s, want %s", c.spec, got, c.want)
		}
	}
	ends := []struct{ prefix, want string }{
		{"a\xff\xff", "b"},
		{"\xff", ""},
		{"", ""},
	}
	for _, c := range ends {
		if got := KeyPrefixEnd(c.prefix); got != c.want {
			t.Errorf("KeyPrefixEnd(%q) = %q, want %q", c.prefix, got, c.want)
		}
	}
	prefixes := []struct{ lo, hi, want string }{
		{"user/", "user0", "user/"},
		{"x2db.token:", KeyPrefixEnd("x2db.token:"), "x2db.token:"},
		{"user/1", "user/5", "user/"},
		{"ab\xff", "ac", "ab\xff"},
		{"a", "m", ""},
		{"user/", "", ""},
		{"", "", ""},
	}
	for _, c := range prefixes {
		if got := KeyRangePrefix(c.lo, c.hi); got != c.want {
			t.Errorf("KeyRangePrefix(%q, %q) = %q, want %q", c.lo, c.hi, got, c.want)
		}
	}
}

// Place every form of a key's history window, and check that each maps onto
// LASTN, START and END: the newest LASTN entries, or the whole history, from
// START on and before END.  Check that a form whose end only the history's own
// eof could place is refused, and so is an empty window.  Check that an offset
// of the smallest i32 reads as that many entries, a refused window leaves LASTN
// 0, a sum past the i64 range holds at the largest i64, and a byte after a
// number is refused.
func TestKeyHistWindow(t *testing.T) {
	cases := []struct {
		rng               string
		lastn, start, end uint64
		ok                bool
	}{
		{"", 0, 0, 0, true},
		{"3", 0, 3, 4, true},
		{"1..3", 0, 1, 3, true},
		{"2..", 0, 2, 0, true},
		{"-10..", 10, 0, 0, true},
		{"eof-1", 1, 0, 0, true},
		{"eof-5..eof-2", 0, 0, 0, false},
		{"eof-3", 0, 0, 0, false},
		{"..3", 0, 0, 3, true},
		{"..0", 0, 0, 0, false},
		{"2..0", 0, 0, 0, false},
		{"5..3", 0, 0, 0, false},
		{"eof-2147483648..", 2147483648, 0, 0, true},
		{"eof+3..", 0, 0, 0, false},
		{"9223372036854775807+5", 0, math.MaxInt64, math.MaxInt64, true},
		{"3x", 0, 0, 0, false},
	}
	for _, c := range cases {
		lastn, start, end, ok := KeyHistWindowMaybe(c.rng)
		// the C++ test checks the window of a refused form only by its ok
		if ok != c.ok || (ok && (lastn != c.lastn || start != c.start || end != c.end)) {
			t.Errorf("KeyHistWindowMaybe(%q) = %d %d %d %v, want %d %d %d %v", c.rng, lastn, start, end, ok, c.lastn, c.start, c.end, c.ok)
		}
	}
	for _, rng := range []string{"eof+3..", "eof-3"} {
		if lastn, _, _, _ := KeyHistWindowMaybe(rng); lastn != 0 {
			t.Errorf("the refused window %s leaves lastn %d", rng, lastn)
		}
	}
}

// chkExpr fails the test when E, an endpoint of the range IN, is other than
// SYMBOL, BASE and OFF.
func chkExpr(t *testing.T, in, role string, e x2.Seqexpr, symbol uint8, base int64, off int32) {
	t.Helper()
	if e.Symbol != symbol || e.Base != base || e.Off != off {
		t.Errorf("the %s of %q is %s %d %d, want %s %d %d", role, in, x2.Seqexpr_symbol_Print(e.Symbol), e.Base, e.Off, x2.Seqexpr_symbol_Print(symbol), base, off)
	}
}

// mustParse returns the range IN, and fails the test when MsgrangeParseStr
// refuses it.
func mustParse(t *testing.T, in string) x2.Msgrange {
	t.Helper()
	r, ok := MsgrangeParseStr(in)
	if !ok {
		t.Fatalf("MsgrangeParseStr(%q) refused the range", in)
	}
	return r
}

// chkResolve fails the test when the range IN, resolved against an open that
// answered OPEN_BEG on a stream whose end is EOF, is other than [BEG, END).
func chkResolve(t *testing.T, in string, eof, openBeg, beg, end int64) {
	t.Helper()
	gotBeg, gotEnd := MsgrangeResolve(mustParse(t, in), eof, openBeg)
	if gotBeg != beg || gotEnd != end {
		t.Errorf("MsgrangeResolve(%q, eof %d, open %d) = [%d, %d), want [%d, %d)", in, eof, openBeg, gotBeg, gotEnd, beg, end)
	}
}

// Parse every production of the position range grammar, and resolve the
// ranges:
// 1. Parse the empty range, one message, a range with both endpoints, with the
// left endpoint left out and with the right one left out or inf, and check
// each endpoint and the single and follow flags.
// 2. Check that malformed text is refused: a bare @, inf with an offset, junk,
// an operator with no digits after it, a byte after a number, a sign the
// grammar has no place for, a hex form, a space, a base past the largest i64
// and an offset past the range of an i32.
// 3. Parse a base of the largest i64 and offsets at both bounds of an i32, and
// check each endpoint.
// 4. Resolve ranges as an ordinary open does, which answers zero, and check
// that a position below zero clamps to zero and a sum past the i64 range holds
// at the largest i64.
// 5. Resolve ranges as a reference open does, and check that a range with no
// left endpoint of its own begins at the position the open answered, and a
// stated left endpoint wins over it.
func TestMsgrangeParse(t *testing.T) {
	// the empty range is the whole stream, [open, eof): the left endpoint is
	// unstated, so the open that matched the stream supplies it
	r := mustParse(t, "")
	if r.Single || r.Follow {
		t.Errorf("the empty range is single %v follow %v", r.Single, r.Follow)
	}
	chkExpr(t, "", "beg", r.Beg, x2.Seqexpr_symbol_open, 0, 0)
	chkExpr(t, "", "end", r.End, x2.Seqexpr_symbol_eof, 0, 0)
	// one message @N
	r = mustParse(t, "10")
	if !r.Single {
		t.Errorf("10 is no single message")
	}
	chkExpr(t, "10", "beg", r.Beg, x2.Seqexpr_symbol_abs, 10, 0)
	// one message @-5, which is eof-5
	r = mustParse(t, "-5")
	if !r.Single {
		t.Errorf("-5 is no single message")
	}
	chkExpr(t, "-5", "beg", r.Beg, x2.Seqexpr_symbol_eof, 0, -5)
	// one message @eof
	r = mustParse(t, "eof")
	if !r.Single {
		t.Errorf("eof is no single message")
	}
	chkExpr(t, "eof", "beg", r.Beg, x2.Seqexpr_symbol_eof, 0, 0)
	// one message @eof+10
	r = mustParse(t, "eof+10")
	chkExpr(t, "eof+10", "beg", r.Beg, x2.Seqexpr_symbol_eof, 0, 10)
	// one message @100-5, the absolute position 95
	r = mustParse(t, "100-5")
	chkExpr(t, "100-5", "beg", r.Beg, x2.Seqexpr_symbol_abs, 100, -5)
	// A..B
	r = mustParse(t, "10..20")
	if r.Single || r.Follow {
		t.Errorf("10..20 is single %v follow %v", r.Single, r.Follow)
	}
	chkExpr(t, "10..20", "beg", r.Beg, x2.Seqexpr_symbol_abs, 10, 0)
	chkExpr(t, "10..20", "end", r.End, x2.Seqexpr_symbol_abs, 20, 0)
	// A.. follows
	r = mustParse(t, "100..")
	if !r.Follow {
		t.Errorf("100.. does not follow")
	}
	chkExpr(t, "100..", "beg", r.Beg, x2.Seqexpr_symbol_abs, 100, 0)
	chkExpr(t, "100..", "end", r.End, x2.Seqexpr_symbol_inf, 0, 0)
	// A..inf is a synonym of A..
	if r = mustParse(t, "100..inf"); !r.Follow {
		t.Errorf("100..inf does not follow")
	}
	// ..B leaves the left endpoint unstated
	r = mustParse(t, "..20")
	if r.Follow {
		t.Errorf("..20 follows")
	}
	chkExpr(t, "..20", "beg", r.Beg, x2.Seqexpr_symbol_open, 0, 0)
	chkExpr(t, "..20", "end", r.End, x2.Seqexpr_symbol_abs, 20, 0)
	// .. is [open, inf), and follows
	r = mustParse(t, "..")
	if !r.Follow {
		t.Errorf(".. does not follow")
	}
	chkExpr(t, "..", "beg", r.Beg, x2.Seqexpr_symbol_open, 0, 0)
	// eof..
	r = mustParse(t, "eof..")
	if !r.Follow {
		t.Errorf("eof.. does not follow")
	}
	chkExpr(t, "eof..", "beg", r.Beg, x2.Seqexpr_symbol_eof, 0, 0)
	// -20..-10
	r = mustParse(t, "-20..-10")
	chkExpr(t, "-20..-10", "beg", r.Beg, x2.Seqexpr_symbol_eof, 0, -20)
	chkExpr(t, "-20..-10", "end", r.End, x2.Seqexpr_symbol_eof, 0, -10)
	// 10..eof+10 mixes the two
	r = mustParse(t, "10..eof+10")
	chkExpr(t, "10..eof+10", "beg", r.Beg, x2.Seqexpr_symbol_abs, 10, 0)
	chkExpr(t, "10..eof+10", "end", r.End, x2.Seqexpr_symbol_eof, 0, 10)
	// a bare @, inf with an offset, junk, and an offset operator with no
	// digits after it
	for _, in := range []string{"@", "inf+1", "abc", "10..abc", "0-", "0+", "eof-", "0-..10"} {
		if _, ok := MsgrangeParseStr(in); ok {
			t.Errorf("MsgrangeParseStr(%q) took a form off the grammar", in)
		}
	}
	// a number is decimal digits alone
	for _, in := range []string{"1x", "1..2..3", "eof+10-5", "-", "..-", "--5", "+5", "eof++5", "0x10", " 5", "5 "} {
		if _, ok := MsgrangeParseStr(in); ok {
			t.Errorf("MsgrangeParseStr(%q) took a number that is no decimal", in)
		}
	}
	// a base reaches the largest i64, and an offset the range of an i32
	r = mustParse(t, "9223372036854775807")
	chkExpr(t, "9223372036854775807", "beg", r.Beg, x2.Seqexpr_symbol_abs, math.MaxInt64, 0)
	r = mustParse(t, "eof-2147483648")
	chkExpr(t, "eof-2147483648", "beg", r.Beg, x2.Seqexpr_symbol_eof, 0, math.MinInt32)
	r = mustParse(t, "-2147483648")
	chkExpr(t, "-2147483648", "beg", r.Beg, x2.Seqexpr_symbol_eof, 0, math.MinInt32)
	r = mustParse(t, "eof+2147483647")
	chkExpr(t, "eof+2147483647", "beg", r.Beg, x2.Seqexpr_symbol_eof, 0, math.MaxInt32)
	for _, in := range []string{"9223372036854775808", "99999999999999999999", "-2147483649", "eof+2147483648", "eof-4294967297"} {
		if _, ok := MsgrangeParseStr(in); ok {
			t.Errorf("MsgrangeParseStr(%q) took a number past its range", in)
		}
	}
	// resolve as an ordinary open does
	chkResolve(t, "", 100, 0, 0, 100)
	chkResolve(t, "0..10", 100, 0, 0, 10)
	chkResolve(t, "eof", 100, 0, 100, 101)
	chkResolve(t, "-10", 100, 0, 90, 91)
	chkResolve(t, "-10..eof", 100, 0, 90, 100)
	chkResolve(t, "-20..-10", 100, 0, 80, 90)
	chkResolve(t, "10..eof+10", 100, 0, 10, 110)
	chkResolve(t, "100..", 50, 0, 100, math.MaxInt64)
	chkResolve(t, "100..inf", 50, 0, 100, math.MaxInt64)
	chkResolve(t, "..50", 100, 0, 0, 50)
	// -100 at eof 5 is -95, which clamps to 0
	chkResolve(t, "-100", 5, 0, 0, 1)
	// a sum past the i64 range holds at the largest i64
	chkResolve(t, "inf", 100, 0, math.MaxInt64, math.MaxInt64)
	chkResolve(t, "9223372036854775807", 100, 0, math.MaxInt64, math.MaxInt64)
	chkResolve(t, "9223372036854775807+5", 100, 0, math.MaxInt64, math.MaxInt64)
	chkResolve(t, "eof+2147483647", math.MaxInt64-1, 0, math.MaxInt64, math.MaxInt64)
	// A reference open answers a position per stream, and a range with no left
	// endpoint of its own begins there, which is how `x2read /cut/x/cut^`
	// resumes at the checkpoint.
	chkResolve(t, "", 100, 40, 40, 100)
	chkResolve(t, "..", 100, 40, 40, math.MaxInt64)
	chkResolve(t, "..90", 100, 40, 40, 90)
	// a stated left endpoint is the reader's own decision, and wins over the
	// position the open offered, in either direction
	chkResolve(t, "10..", 100, 40, 10, math.MaxInt64)
	chkResolve(t, "60..", 100, 40, 60, math.MaxInt64)
	chkResolve(t, "eof..", 100, 40, 100, math.MaxInt64)
	chkResolve(t, "50", 100, 40, 50, 51)
}

// Resolve every position range form that the x2read README defines, the cases
// that gox2read's own range parse was tested with, and check each read:
// 1. Resolve each form against an open that answered start 0 and eof 30, and
// the forms that leave the left endpoint out against start 3.
// 2. Check that each form off the grammar is refused, and so is a form with a
// byte after an endpoint's number: `eof+10-5` and `1..2..3`.
func TestReadRange(t *testing.T) {
	cases := []struct {
		in       string
		start    int64
		beg, end int64
	}{
		{"7", 0, 7, 8},
		{"0..2", 0, 0, 2},
		{"..5", 0, 0, 5},
		{"1..eof", 0, 1, 30},
		{"..eof", 0, 0, 30},
		{"..", 0, 0, math.MaxInt64},
		{"3..", 0, 3, math.MaxInt64},
		{"3..inf", 0, 3, math.MaxInt64},
		{"eof..", 0, 30, math.MaxInt64},
		{"eof..eof+4", 0, 30, 34},
		{"-5..eof", 0, 25, 30},
		{"-20..-10", 0, 10, 20},
		{"1..eof+3", 0, 1, 33},
		{"eof-1", 0, 29, 30},
		{"5+2..eof-2", 0, 7, 28},
		{"-50..eof", 0, 0, 30},
		{"..5", 3, 3, 5},
		{"..", 3, 3, math.MaxInt64},
		{"", 3, 3, 30},
	}
	for _, c := range cases {
		chkResolve(t, c.in, 30, c.start, c.beg, c.end)
	}
	for _, in := range []string{"eof+10-5", "x..y", "inf+3", "5..eof+", "eof+x", "1..2..3"} {
		if _, ok := MsgrangeParseStr(in); ok {
			t.Errorf("MsgrangeParseStr(%q) took a form off the grammar", in)
		}
	}
}
