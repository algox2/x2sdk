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
// Source: go/lib_x2prot/msgrange.go
//

// Package lib_x2prot is the part of the C++ lib_x2prot that the Go tools share:
// the stream address `<path>[@<range>][:<index>][<key>]...`, its position
// range and its key part.  Each function translates the function of
// cpp/lib_x2prot/msgrange.cpp under the same name, in the same order, on the
// generated x2.Keyspec, x2.Seqexpr and x2.Msgrange of go/gen/x2.  The grammar
// is in txt/exe/x2read/README.md.
//
// A key is bytes, as in the C++ code, and a Go string holds them, so every
// function here reads and writes a key byte for byte.  A bracket escapes a byte
// as `%` and two hex digits, keys sort by their bytes, and KeyPrefixEnd raises
// the last byte of a prefix and drops its trailing 0xff bytes.
//
// A C++ function that fills out parameters and returns a bool returns its
// results here, followed by ok.  It returns the partial results when ok is
// false too, as the C++ function leaves them in its out parameters.  A C++
// parameter that is a const reference is a value here, and one the function may
// write is a pointer.
//
// The generated package go/gen/lib_x2prot has the same package name, so a file
// that imports both names the generated one under an alias.
package lib_x2prot

import (
	"math"
	"strings"

	"algox2/go/algo_lib"
	"algox2/go/gen/x2"
)

// SplitStreamSpec splits INPUT at its first `@` and returns NAME, what stands
// before it, and RNG, what stands after it.  When INPUT holds no `@`, NAME is
// INPUT and RNG is empty.  When `@` is the last byte, RNG is empty as well.  A
// caller treats a bare `@` as malformed, and this function only splits.
func SplitStreamSpec(input string) (name, rng string) {
	name, rng, _ = strings.Cut(input, "@")
	return name, rng
}

// KeyDecodeMaybe decodes IN, the text of a bracket in a key address, and
// returns the key OUT.  A key is bytes, and a bracket writes each byte as
// itself or as `%` and two hex digits, so `%5D` is a `]` and `%25` a `%`.  A
// `%` with nothing after it ends a prefix: it sets PREFIX and adds no byte.  A
// `%` followed by anything but two hex digits is malformed, and OK is false
// with OUT holding the bytes decoded before it.
func KeyDecodeMaybe(in string) (out string, prefix bool, ok bool) {
	var ret strings.Builder
	ok = true
	i := 0
	for ok && i < len(in) {
		c := in[i]
		var hi, lo byte
		escape := c == '%' && i+2 < len(in)
		if escape {
			var hiOk, loOk bool
			hi, hiOk = algo_lib.ParseHex1(in[i+1])
			lo, loOk = algo_lib.ParseHex1(in[i+2])
			escape = hiOk && loOk
		}
		if c != '%' {
			ret.WriteByte(c)
			i++
		} else if i == len(in)-1 {
			prefix = true
			i++
		} else if escape {
			ret.WriteByte(hi*16 + lo)
			i += 3
		} else {
			ok = false
		}
	}
	return ret.String(), prefix, ok
}

// KeyEncode returns KEY in the form a bracket of a key address holds it, the
// inverse of KeyDecodeMaybe: `%`, `]` and every control byte are written as `%`
// and two hex digits, and every other byte as itself.  The C++ function appends
// to its out parameter, and the caller here appends the result.
func KeyEncode(key string) string {
	var out strings.Builder
	for i := 0; i < len(key); i++ {
		c := key[i]
		if c == '%' || c == ']' || c < 0x20 || c == 0x7f {
			out.WriteByte('%')
			out.WriteByte("0123456789ABCDEF"[c>>4])
			out.WriteByte("0123456789ABCDEF"[c&15])
		} else {
			out.WriteByte(c)
		}
	}
	return out.String()
}

// KeyPrefixEnd returns the first key past every key that starts with PREFIX,
// the end of the key range a prefix names.  It returns an empty key, an open
// end, when no key follows them all.  Keys sort by their bytes, so the end is
// PREFIX with its trailing 0xff bytes dropped and its last byte raised by one.
// An empty prefix, or one of 0xff bytes alone, starts every key to the last.
func KeyPrefixEnd(prefix string) string {
	n := len(prefix)
	for n > 0 && prefix[n-1] == 0xff {
		n--
	}
	ret := ""
	if n > 0 {
		ret = prefix[:n-1] + string([]byte{prefix[n-1] + 1})
	}
	return ret
}

// KeyRangePrefix returns the longest prefix of LO that every key from LO up to
// HI, HI excluded, starts with: the key address that names every key of the
// range.  An empty HI is an open end.  A prefix p covers the range when HI is
// at most KeyPrefixEnd(p), the first key past every key p starts.  So the range
// that a prefix read [p%] asks for gives p back, and a range whose keys share
// no first byte gives the empty prefix, every key of the index.
func KeyRangePrefix(lo, hi string) string {
	n := len(lo)
	covered := false
	for !covered {
		end := KeyPrefixEnd(lo[:n])
		covered = n == 0 || len(end) == 0 || (len(hi) > 0 && end >= hi)
		if !covered {
			n--
		}
	}
	return lo[:n]
}

// SplitKeyAddr splits SPEC, a stream address, into NAME, the path it names,
// RNG, the position range after its `@`, and KEYSPEC, the keys it names.  OK
// is false when its key part is malformed.  The grammar is
//
//	<path>[@<range>]
//	<path>[@<range>][:<index>][<key>]
//	<path>[@<range>][:<index>][<prefix>%]
//	<path>[@<range>][:<index>][<beg>]..[<end>]
//	<path>[@<range>][:<index>][<key>|<prefix>%]@<histrange>
//
// A path holds none of `@`, `:` and `[`, so the first of them ends it.  A range
// holds neither `:` nor `[`, so the first of those ends the range.  A range
// ahead of a key part comes back with the rest of the address, and every reader
// refuses it, since a key names no position.  A bracket runs to the
// first `]` after its `[` and holds one key, encoded (KeyDecodeMaybe).  So it
// may hold `..`, `@` and `:` as they are, and a `]` or a `%` escaped.  A
// bracket ending in `%` names every key that starts with what stands before the
// `%`, and an empty bracket is the prefix of every key.  Around `..` the two
// brackets bound a range, an empty one an open end, and neither may be a
// prefix.  An @ after the key part names positions of each key's history, the
// way an @ after a path names positions of a stream.  So `s[k]@-10..` is the
// key's last ten values, and `s:index[5]@-10..` the last ten records of id 5.
// An address with no bracket names no keys, and an index named with no bracket
// is malformed.
func SplitKeyAddr(spec string) (name, rng string, keyspec x2.Keyspec, ok bool) {
	endPath := len(spec)
	for i := len(spec) - 1; i >= 0; i-- {
		c := spec[i]
		if c == '@' || c == ':' || c == '[' {
			endPath = i
		}
	}
	name = spec[:endPath]
	rng = ""
	keyspec = x2.Keyspec{}
	rest := spec[endPath:]
	ok = true
	if strings.HasPrefix(rest, "@") {
		endRange := len(rest)
		for i := len(rest) - 1; i >= 1; i-- {
			if rest[i] == ':' || rest[i] == '[' {
				endRange = i
			}
		}
		rng = rest[1:endRange]
		rest = rest[endRange:]
	}
	if len(rest) > 0 {
		if strings.HasPrefix(rest, ":") {
			openAt := strings.IndexByte(rest, '[')
			ok = openAt > 1
			// with no `[` the index runs to the end, as ch_FirstN clips a
			// negative count to the whole string
			indexEnd := openAt
			if openAt < 0 {
				indexEnd = len(rest)
			}
			keyspec.Index = rest[1:indexEnd]
			if ok {
				rest = rest[openAt:]
			} else {
				rest = ""
			}
		}
		closeAt := -1
		if ok {
			closeAt = strings.IndexByte(rest, ']')
		}
		ok = ok && strings.HasPrefix(rest, "[") && closeAt > 0
		if ok {
			beg := rest[1:closeAt]
			keyspec.Keyed = true
			keyspec.Beg, keyspec.Prefix, ok = KeyDecodeMaybe(beg)
			rest = rest[closeAt+1:]
			keyspec.Range = strings.HasPrefix(rest, "..")
			keyspec.Hist = !keyspec.Range && strings.HasPrefix(rest, "@")
			if keyspec.Hist {
				keyspec.Histrange = rest[1:]
			}
			if keyspec.Range {
				rest = rest[2:]
			} else if keyspec.Hist {
				rest = ""
			}
			ok = ok && !(keyspec.Range && keyspec.Prefix)
			keyspec.Prefix = keyspec.Prefix || (len(beg) == 0 && !keyspec.Range)
		}
		if ok && len(rest) > 0 {
			endprefix := false
			closeAt = strings.IndexByte(rest, ']')
			ok = keyspec.Range && strings.HasPrefix(rest, "[") && closeAt == len(rest)-1
			if ok {
				keyspec.End, endprefix, ok = KeyDecodeMaybe(rest[1:closeAt])
			}
			ok = ok && !endprefix
		}
	}
	return name, rng, keyspec, ok
}

// KeyAddrStr returns the address of PATH followed by the key part that KEYSPEC
// states, the inverse of SplitKeyAddr.  Each key is encoded (KeyEncode), a
// prefix is closed by `%`, and the prefix of every key is written `[]`.
func KeyAddrStr(path string, keyspec *x2.Keyspec) string {
	var ret strings.Builder
	ret.WriteString(path)
	if len(keyspec.Index) > 0 {
		ret.WriteString(":" + keyspec.Index)
	}
	if keyspec.Keyed {
		ret.WriteString("[")
		ret.WriteString(KeyEncode(keyspec.Beg))
		if keyspec.Prefix && len(keyspec.Beg) > 0 {
			ret.WriteString("%]")
		} else {
			ret.WriteString("]")
		}
	}
	if keyspec.Range {
		ret.WriteString("..")
	}
	if keyspec.Range && len(keyspec.End) > 0 {
		ret.WriteString("[")
		ret.WriteString(KeyEncode(keyspec.End))
		ret.WriteString("]")
	}
	if keyspec.Hist {
		ret.WriteString("@" + keyspec.Histrange)
	}
	return ret.String()
}

// MakeKeyAddr returns the address of the keys of the stream PATH that KEY
// names: every key that starts with KEY when PREFIX is set, and KEY alone when
// it is clear, with KEY encoded (KeyAddrStr).  With FOLLOW the address follows
// those keys (`@..`), and without it the address reads each key's newest
// record once.
func MakeKeyAddr(path, key string, prefix, follow bool) string {
	var keyspec x2.Keyspec
	keyspec.Keyed = true
	keyspec.Beg = key
	keyspec.Prefix = prefix
	keyspec.Hist = follow
	if follow {
		keyspec.Histrange = ".."
	}
	return KeyAddrStr(path, &keyspec)
}

// KeyAddrRange turns KEYSPEC, a key address, into the key range a reader asks
// for.  One key is a range whose two ends are that key.  The committer reads it
// by the index's own rule, cut to the index's width or taken as an id, and only
// the committer knows which rule the index takes.  A prefix is the range from
// the prefix to the first key past every key it starts (KeyPrefixEnd), so the
// empty prefix is the open range of every key the index holds.  A key's
// history stays a read of that one key.
func KeyAddrRange(keyspec *x2.Keyspec) {
	point := keyspec.Keyed && !keyspec.Range && !keyspec.Hist && !keyspec.Prefix
	prefix := keyspec.Keyed && !keyspec.Hist && keyspec.Prefix
	if point {
		keyspec.End = keyspec.Beg
	}
	if prefix {
		keyspec.End = KeyPrefixEnd(keyspec.Beg)
		keyspec.Prefix = false
	}
	keyspec.Range = keyspec.Keyed && !keyspec.Hist
}

// readDecimalMaybe reads IN, a decimal number, and returns its value OUT, and
// OK says whether IN holds one whose value is at most MAX.  IN holds digits
// alone, so an empty text, a sign, a space, a hex form or any byte after the
// digits makes it malformed, and so does a value past MAX.  A range names a
// position in decimal, and a reader that took `1x` as 1 or `1..2..3` as 1..2
// would read a range nobody wrote.
func readDecimalMaybe(in string, max int64) (out int64, ok bool) {
	ok = len(in) > 0
	out = 0
	for i := 0; ok && i < len(in); i++ {
		c := in[i]
		digit := int64(c) - '0'
		ok = c >= '0' && c <= '9' && out <= (max-digit)/10
		if ok {
			out = out*10 + digit
		}
	}
	return out, ok
}

// addClamp returns A plus B, held at the largest or the smallest i64 where the
// sum would pass it.  A position near either end of the i64 range, `inf` taken
// as one message or a base of the largest i64 with an offset, then resolves to
// the end it reached.
func addClamp(a, b int64) int64 {
	var ret int64
	if b > 0 && a > math.MaxInt64-b {
		ret = math.MaxInt64
	} else if b < 0 && a < math.MinInt64-b {
		ret = math.MinInt64
	} else {
		ret = a + b
	}
	return ret
}

// SeqexprParseStr parses IN, one endpoint of a position range, and returns it
// as OUT, and OK says whether IN is one.  The forms are
//
//	<integer>                    absolute, base=N, off=0
//	-<integer>                   eof-relative shorthand: symbol=eof, off=-N
//	eof | inf                    symbol=eof/inf, base=0, off=0
//	eof('+'|'-')<integer>        symbol=eof, off=+/-N
//	inf('+'|'-')<integer>        refused, since inf takes no offset
//	<integer>('+'|'-')<integer>  symbol=abs, base=N, off=+/-M
//
// An <integer> is decimal digits alone (readDecimalMaybe).  A base reaches the
// largest i64 and an offset the range of an i32, so `eof-2147483648` reads and
// `eof+2147483648` is refused.  At most one '+' or '-' follows the optional
// leading '-' of the eof shorthand.  IN is refused when it is empty, holds a
// byte past a number, holds a number past its range, or takes any other form.
func SeqexprParseStr(in string) (out x2.Seqexpr, ok bool) {
	ok = len(in) > 0
	out.Symbol = x2.Seqexpr_symbol_abs
	out.Base = 0
	out.Off = 0
	leadingNeg := ok && in[0] == '-'
	if leadingNeg {
		var n int64
		n, ok = readDecimalMaybe(in[1:], -math.MinInt32)
		if ok {
			out.Symbol = x2.Seqexpr_symbol_eof
			out.Off = int32(-n)
		}
	} else {
		// The operator splits <prefix> [ ('+'|'-') <offset> ].  It is the first
		// '+' or '-' past position 0, so a leading sign is no operator.
		op := -1
		for i := 1; ok && i < len(in); i++ {
			if in[i] == '+' || in[i] == '-' {
				op = i
				break
			}
		}
		prefix := in
		offstr := ""
		if op >= 0 {
			prefix = in[:op]
			offstr = in[op+1:]
		}
		if prefix == "eof" {
			out.Symbol = x2.Seqexpr_symbol_eof
		} else if prefix == "inf" {
			out.Symbol = x2.Seqexpr_symbol_inf
		} else {
			n, nok := readDecimalMaybe(prefix, math.MaxInt64)
			ok = ok && nok
			if ok {
				out.Symbol = x2.Seqexpr_symbol_abs
				out.Base = n
			}
		}
		// apply the offset, when there is one
		if ok && op >= 0 {
			neg := in[op] == '-'
			offMax := int64(math.MaxInt32)
			if neg {
				offMax = -math.MinInt32
			}
			var offN int64
			offN, ok = readDecimalMaybe(offstr, offMax)
			ok = ok && out.Symbol != x2.Seqexpr_symbol_inf
			if ok {
				if neg {
					offN = -offN
				}
				out.Off = int32(offN)
			}
		}
	}
	return out, ok
}

// MsgrangeParseStr parses a position range from IN and returns it as OUT, and
// OK says whether IN is one.  The grammar, which txt/exe/x2read/README.md
// documents for the reader:
//
//	""            the whole stream, [open, eof)
//	<seq>         the single message at seq
//	<seq>..       [seq, inf), follow
//	..<seq>       [open, seq)
//	<seq>..<seq>  [a, b)
//
// A range that states no left endpoint leaves it at the `open` symbol.  That
// symbol resolves to the position the open answered with: zero for an ordinary
// open, the checkpoint's position for a reference open.  The form `A-B` is one
// endpoint with a negative offset: the single message at A-B.  OK is false
// when an endpoint is off the grammar (SeqexprParseStr).
func MsgrangeParseStr(in string) (out x2.Msgrange, ok bool) {
	out.Beg.Symbol = x2.Seqexpr_symbol_open
	out.Beg.Base = 0
	out.Beg.Off = 0
	out.End.Symbol = x2.Seqexpr_symbol_abs
	out.End.Base = 0
	out.End.Off = 0
	out.Follow = false
	out.Single = false
	ok = true
	if len(in) == 0 {
		// the empty range is [open, eof): the defaults stand, and the end is eof
		out.End.Symbol = x2.Seqexpr_symbol_eof
	} else {
		sep := strings.Index(in, "..")
		if sep < 0 {
			// one message
			out.Beg, ok = SeqexprParseStr(in)
			out.Single = ok
		} else {
			left := in[:sep]
			right := in[sep+2:]
			if len(left) > 0 {
				out.Beg, ok = SeqexprParseStr(left)
			}
			// An empty right endpoint is an open upper end, which follows.  So
			// is "inf", which -end:inf command lines used.
			if !ok {
				// the left endpoint is malformed
			} else if len(right) == 0 {
				out.Follow = true
				out.End.Symbol = x2.Seqexpr_symbol_inf
			} else {
				out.End, ok = SeqexprParseStr(right)
				out.Follow = ok && out.End.Symbol == x2.Seqexpr_symbol_inf
			}
		}
	}
	return out, ok
}

// resolveSeqexpr returns the position that E names for a stream whose end is
// CURRENT_EOF, read by an open that said to start at OPEN_BEG.  inf is the
// largest i64, eof+/-off is CURRENT_EOF + off, and open+/-off is OPEN_BEG + off,
// each sum held inside the i64 range (addClamp).  The floor of 0 is the job of
// MsgrangeResolve, since it depends on which endpoint E is.
func resolveSeqexpr(e x2.Seqexpr, currentEof, openBeg int64) int64 {
	var ret int64
	switch e.Symbol {
	case x2.Seqexpr_symbol_abs:
		ret = addClamp(e.Base, int64(e.Off))
	case x2.Seqexpr_symbol_eof:
		ret = addClamp(currentEof, int64(e.Off))
	case x2.Seqexpr_symbol_open:
		ret = addClamp(openBeg, int64(e.Off))
	default:
		ret = math.MaxInt64
	}
	return ret
}

// MsgrangeResolve returns the absolute positions [BEG_SEQ, END_SEQ) that the
// range R names, given CURRENT_EOF, the stream's current end, and OPEN_BEG,
// the position at which the open that matched this stream says to start.
//
// OPEN_BEG makes a resume work through the same range grammar that every other
// read uses.  A reader that names a group's reference (`/cut/x/cut^`) states no
// left endpoint of its own, because the checkpoint states it, and the open-ack
// carries the component's position per stream.  So an unstated left endpoint
// resolves to OPEN_BEG.  An ordinary open states no position and answers zero,
// so it resolves the endpoint to the beginning of the stream.
//
// A negative position clamps to 0.  A single message ends at BEG_SEQ+1, held at
// the largest i64.  A range that follows ends at the largest i64, which tells
// the caller that the range has no upper bound.
func MsgrangeResolve(r x2.Msgrange, currentEof, openBeg int64) (begSeq, endSeq int64) {
	begSeq = resolveSeqexpr(r.Beg, currentEof, openBeg)
	if begSeq < 0 {
		begSeq = 0
	}
	if r.Single {
		endSeq = addClamp(begSeq, 1)
	} else if r.Follow {
		endSeq = math.MaxInt64
	} else {
		endSeq = resolveSeqexpr(r.End, currentEof, openBeg)
		if endSeq < 0 {
			endSeq = 0
		}
	}
	return begSeq, endSeq
}

// KeyFollowQ returns true when KEYSPEC follows its key or prefix: its window
// after the key part is `..`, open at both ends, as in `s[k]@..` and
// `s[p%]@..`.  A follow reads each key's newest value and then each newer value
// as it lands, and never ends.  Every other window reads the key's history
// once: `s[k]@-10..` its last ten values, `s[k]@..eof` every value it holds.
func KeyFollowQ(keyspec *x2.Keyspec) bool {
	ret := false
	if keyspec.Hist {
		rng, ok := MsgrangeParseStr(keyspec.Histrange)
		ret = ok && rng.Follow && rng.Beg.Symbol == x2.Seqexpr_symbol_open
	}
	return ret
}

// KeyHistWindowMaybe returns the window of a key's history that RNG names, in
// the form an index-record read takes it, and OK says whether RNG names one.
// The window is the newest LASTN entries, or the whole history when LASTN is 0,
// from index seq START on and before END, or to the end when END is 0.  An
// empty RNG is every value; `N` is the one at N, `N..M` those from N up to M,
// `..M` those before M, `-N..` and `eof-N..` the newest N, and `eof-1` the
// newest.  A range whose end the history's own eof decides elsewhere, such as
// `eof-5..eof-2`, needs the history's eof, which the reader lacks, and is
// refused.  So is one that follows the history past its end.  A window `N..M`
// whose end is at or before its start is empty, and is refused too, because an end
// of 0 reads as the open end it means on the wire, so `@..0` would read every
// value.
func KeyHistWindowMaybe(rng string) (lastn, start, end uint64, ok bool) {
	var r x2.Msgrange
	ok = len(rng) == 0
	if !ok {
		r, ok = MsgrangeParseStr(rng)
	}
	begAbs := r.Beg.Symbol == x2.Seqexpr_symbol_abs
	begEof := r.Beg.Symbol == x2.Seqexpr_symbol_eof
	begOpen := r.Beg.Symbol == x2.Seqexpr_symbol_open
	endAbs := r.End.Symbol == x2.Seqexpr_symbol_abs
	endOpen := r.End.Symbol == x2.Seqexpr_symbol_inf || (r.End.Symbol == x2.Seqexpr_symbol_eof && r.End.Off == 0)
	begAbsSeq := max(0, addClamp(r.Beg.Base, int64(r.Beg.Off)))
	lastn = 0
	start = 0
	end = 0
	switch {
	case !ok || len(rng) == 0:
		// malformed, or every value
	case r.Single && begAbs:
		start = uint64(begAbsSeq)
		end = uint64(addClamp(begAbsSeq, 1))
	case r.Single && begEof:
		ok = r.Beg.Off == -1
		if ok {
			lastn = 1
		}
	case r.Single:
		ok = false
	case begEof:
		ok = r.Beg.Off < 0 && endOpen
		if ok {
			lastn = uint64(-int64(r.Beg.Off))
		}
	case begAbs || begOpen:
		if begAbs {
			start = uint64(begAbsSeq)
		}
		if endAbs {
			end = uint64(max(0, addClamp(r.End.Base, int64(r.End.Off))))
		}
		ok = endOpen || (endAbs && end > start)
	default:
		ok = false
	}
	return lastn, start, end, ok
}
