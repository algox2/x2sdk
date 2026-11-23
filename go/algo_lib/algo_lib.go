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
// Source: go/algo_lib/algo_lib.go
//

// Package algo_lib is the part of the C++ algo_lib that the Go tools share.  A
// tool reads a line of ssim as a Tuple and prints an attribute with Keyval, and
// it prints a double and an algo.UnTime with Double and UnTime, so every line a
// Go tool prints reads as the C++ tool's line does.
package algo_lib

import (
	"fmt"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"
)

// Attr is one name:value attribute of a tuple.
type Attr struct {
	Name  string
	Value string
}

// Tuple is an ssim tuple, as algo::Tuple holds one: the head, which is the
// value of its first word, and the name:value attributes after it, in order.  A
// name may repeat, as the istream attributes of an x2bench open do.
type Tuple struct {
	Head  string
	Attrs []Attr
}

// ReadTuple returns the tuple that LINE holds, read as algo::Tuple_ReadStrptr
// reads one.  A word is a name and a value joined by a colon, or a value
// alone, and either part may be quoted with " or '.  The first word is the
// head.  Reading stops at a # outside a quote and at a word it can not start,
// and an unterminated quote takes the rest of the line.
func ReadTuple(line string) Tuple {
	var ret Tuple
	first := true
	for i := skipWs(line, 0); i < len(line) && line[i] != '#'; {
		value, end := readWord(line, i, false)
		name := ""
		if end < len(line) && line[end] == ':' {
			name = value
			value, end = readWord(line, end+1, true)
		}
		if end == i {
			break
		}
		if first {
			ret.Head = value
		} else {
			ret.Attrs = append(ret.Attrs, Attr{name, value})
		}
		first = false
		i = skipWs(line, end)
	}
	return ret
}

// Get returns the value of the first attribute named KEY, or "".
func (t *Tuple) Get(key string) string {
	for _, a := range t.Attrs {
		if a.Name == key {
			return a.Value
		}
	}
	return ""
}

// skipWs returns the index of the first byte of S from I on that is not white
// space.
func skipWs(s string, i int) int {
	for i < len(s) && strings.IndexByte(" \t\r\n", s[i]) >= 0 {
		i++
	}
	return i
}

// unescape reads the C escape of S whose first byte, the one after the
// backslash, is at I, as algo::UnescapeC does, and returns the byte it stands
// for with the index after it: \a \b \f \n \r \t \v, up to three octal digits,
// or x and up to two hex digits.  Any other byte stands for itself.  It returns
// ok false for an x with no hex digit and for a backslash at the end of S.
func unescape(s string, i int) (byte, int, bool) {
	digits := func(from, max, base int) (byte, int, bool) {
		n, j := 0, from
		for ; j < len(s) && j < from+max; j++ {
			c := s[j]
			if c >= 'A' && c <= 'F' {
				c += 'a' - 'A'
			}
			d := strings.IndexByte("0123456789abcdef", c)
			if d < 0 || d >= base {
				break
			}
			n = n*base + d
		}
		return byte(n), j, j > from
	}
	if i >= len(s) {
		return 0, i, false
	}
	switch c := s[i]; c {
	case 'a':
		return 0x07, i + 1, true
	case 'b':
		return 0x08, i + 1, true
	case 'f':
		return 0x0c, i + 1, true
	case 'n':
		return '\n', i + 1, true
	case 'r':
		return '\r', i + 1, true
	case 't':
		return '\t', i + 1, true
	case 'v':
		return 0x0b, i + 1, true
	case 'x', 'X':
		return digits(i+1, 2, 16)
	case '0', '1', '2', '3', '4', '5', '6', '7':
		return digits(i, 3, 8)
	default:
		return c, i + 1, true
	}
}

// readWord reads one word of S at byte I, as algo::cstring_ReadCmdarg does, and
// returns it with the index after it.  A quoted word ends at its closing quote,
// and a backslash inside it escapes the next character as in C (unescape).  A
// raw newline or a bad escape inside a quoted word ends the word and the line.
// A bare word ends at white space or a bracket, and a bare name, which VALUE
// false asks for, also at a colon.
func readWord(s string, i int, value bool) (string, int) {
	var ret strings.Builder
	if i < len(s) && (s[i] == '"' || s[i] == '\'') {
		q := s[i]
		for i++; i < len(s); {
			c := s[i]
			i++
			switch {
			case c == q:
				return ret.String(), i
			case c == '\n' || c == '\r':
				return ret.String(), len(s)
			case c == '\\':
				e, next, ok := unescape(s, i)
				if !ok {
					return ret.String(), len(s)
				}
				ret.WriteByte(e)
				i = next
			default:
				ret.WriteByte(c)
			}
		}
		return ret.String(), i
	}
	stop := "[]{}()\t \r\n"
	if !value {
		stop += ":"
	}
	j := i
	for j < len(s) && strings.IndexByte(stop, s[j]) < 0 {
		j++
	}
	return s[i:j], j
}

// ParseHex1 returns the value of C, one hex digit in upper or lower case, as
// algo::ParseHex1 reads one.  It returns ok false when C is no hex digit.
func ParseHex1(c byte) (byte, bool) {
	switch {
	case c >= '0' && c <= '9':
		return c - '0', true
	case c >= 'a' && c <= 'f':
		return c - 'a' + 10, true
	case c >= 'A' && c <= 'F':
		return c - 'A' + 10, true
	}
	return 0, false
}

// Keyval returns KEY and VALUE as algo::PrintAttrSpace prints an attribute: two
// spaces, the key, a colon, and the value as ssim.
func Keyval(key, value string) string {
	return "  " + key + ":" + SsimVal(value)
}

// SsimVal returns S as an ssim value, printed as algo::strptr_PrintSsim prints
// it: bare when S is not empty and every byte is one the ssim tools print bare,
// and quoted with C escapes otherwise.
func SsimVal(s string) string {
	bare := s != ""
	balance := 0
	for i := 0; i < len(s); i++ {
		c := s[i]
		bare = bare && (c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c >= '0' && c <= '9' || strings.IndexByte("_;&*^%$@.!:,+/-", c) >= 0)
		switch c {
		case '\'':
			balance++
		case '"':
			balance--
		}
	}
	if bare {
		return s
	}
	quote := byte('"')
	if balance < 0 {
		quote = '\''
	}
	var ret strings.Builder
	ret.WriteByte(quote)
	for i := 0; i < len(s); {
		_, size := utf8.DecodeRuneInString(s[i:])
		if size > 1 {
			ret.WriteString(s[i : i+size])
		} else {
			ssimByte(&ret, s[i], quote)
			size = 1
		}
		i += size
	}
	ret.WriteByte(quote)
	return ret.String()
}

// ssimByte writes byte C of a value quoted with QUOTE to RET, escaped as the
// C++ _PrintQuotedChar escapes it.
func ssimByte(ret *strings.Builder, c, quote byte) {
	switch {
	case c == quote || c == '\\':
		ret.WriteByte('\\')
		ret.WriteByte(c)
	case c == '\n':
		ret.WriteString(`\n`)
	case c == '\t':
		ret.WriteString(`\t`)
	case c == '\r':
		ret.WriteString(`\r`)
	case c < 32 || c >= 127:
		fmt.Fprintf(ret, `\%03o`, c)
	default:
		ret.WriteByte(c)
	}
}

// Double returns V as the C++ tools print a double, with C's printf %g: six
// significant digits, trailing zeros dropped, and an exponent for a magnitude
// below 1e-4 or from 1e6 up.
func Double(v float64) string {
	return strconv.FormatFloat(v, 'g', 6, 64)
}

// Uuid returns the 16 bytes V as algo::Uuid_Print prints an algo.Uuid:
// lowercase hex in the groups 8-4-4-4-12, joined by dashes.
func Uuid(v [16]byte) string {
	return fmt.Sprintf("%x-%x-%x-%x-%x", v[0:4], v[4:6], v[6:8], v[8:10], v[10:16])
}

// ReadUuid returns the 16 bytes TEXT holds as hex, as algo::Uuid_ReadStrptrMaybe
// reads them: 16 pairs of hex digits, with a dash allowed before any pair, and
// nothing after the last pair.  It returns false for any other text.
func ReadUuid(text string) ([16]byte, bool) {
	var ret [16]byte
	hex := func(c byte) (byte, bool) {
		switch {
		case c >= '0' && c <= '9':
			return c - '0', true
		case c >= 'a' && c <= 'f':
			return c - 'a' + 10, true
		case c >= 'A' && c <= 'F':
			return c - 'A' + 10, true
		}
		return 0, false
	}
	pos, index, ok := 0, 0, true
	for ok && index < len(ret) && pos < len(text) {
		if text[pos] == '-' {
			pos++
			continue
		}
		hi, okhi := hex(text[pos])
		lo, oklo := byte(0), false
		if pos+1 < len(text) {
			lo, oklo = hex(text[pos+1])
		}
		ok = okhi && oklo
		ret[index] = hi<<4 | lo
		pos += 2
		index++
	}
	ok = ok && index == len(ret) && pos == len(text)
	if !ok {
		ret = [16]byte{}
	}
	return ret, ok
}

// UnTime returns T as the C++ tools print an algo.UnTime: the local date and
// time to the second, ISO 8601, then a dot and the nanoseconds with their
// trailing zeros dropped, when there are any, then the zone's offset, as in
// -05:00, so the text names T on every host.  The epoch, the zero algo.UnTime,
// and Go's zero time are the unset value and print as the empty string.
func UnTime(t time.Time) string {
	ret := ""
	if !t.IsZero() && t.UnixNano() != 0 {
		ret = t.Format("2006-01-02T15:04:05.999999999-07:00")
	}
	return ret
}
