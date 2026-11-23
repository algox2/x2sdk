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
// Target: rslib_x2prot (custom) -- The Rust port of lib_x2prot: schema ids, openacr layouts, stream addresses and key parts
// Source: rs/lib_x2prot/src/msgrange.rs
//

//! The stream address `<path>[@<range>][:<index>][<key>]...`, its position
//! range and its key part, as cpp/lib_x2prot/msgrange.cpp parses and prints
//! them.  Each function translates the C++ function of the same name, in the
//! same order, on the generated x2.Keyspec, x2.Seqexpr and x2.Msgrange.  The
//! grammar is in txt/exe/x2read/README.md.
//!
//! A C++ function that returns a bool and fills out parameters returns a tuple
//! here.  The bool comes first, then each out parameter in the C++ order.  The
//! tuple holds what the C++ function fills in even when the bool is false, so
//! a caller may print the parts of a malformed address.
//!
//! C++ holds a key as bytes.  The generated Keyspec holds it as a String, so a
//! key here is its UTF-8 text.  key_decode_maybe decodes an escape to one byte
//! and reads the bytes as UTF-8, and a byte that is no part of a UTF-8
//! character decodes to U+FFFD.  key_encode writes each character's UTF-8
//! bytes, and escapes the control characters, `%` and `]`.  UTF-8 bytes sort in
//! the order of their code points, so key_prefix_end and key_range_prefix work
//! on code points.  U+10FFFF takes the place of the byte 0xff, and a code point
//! raised by one steps over the surrogates.

use x2gen::x2::{Keyspec, Msgrange, Seqexpr};

/// Splits INPUT, a `stream@range`, at its first `@`, and returns the name
/// before it and the range after it.  An INPUT with no `@` is the name alone,
/// with an empty range.  An `@` at the end gives an empty range too, and a
/// caller should refuse that bare `@`, since this function only splits.
pub fn split_stream_spec(input: &str) -> (String, String) {
    let (name, range) = input.split_once('@').unwrap_or((input, ""));
    (name.to_string(), range.to_string())
}

/// Decodes INPUT, the text of a bracket in a key address, and returns false
/// when it holds a malformed escape, then the key, then the prefix flag.  A key
/// is bytes, and a bracket writes each byte as itself or as `%` and two hex
/// digits, so `%5D` is a `]` and `%25` a `%`.  A `%` with nothing after it ends
/// a prefix: it sets the prefix flag and adds no byte.  A `%` followed by
/// anything but two hex digits is malformed, and the key then holds the bytes
/// decoded before it.  The bytes are read as UTF-8.
pub fn key_decode_maybe(input: &str) -> (bool, String, bool) {
    let s = input.as_bytes();
    let hex = |j: usize| s.get(j).and_then(|&d| char::from(d).to_digit(16));
    let mut ok = true;
    let mut prefix = false;
    let mut out = Vec::new();
    let mut i = 0;
    while ok && i < s.len() {
        let c = s[i];
        let escape = if c == b'%' {
            hex(i + 1).zip(hex(i + 2))
        } else {
            None
        };
        if c != b'%' {
            out.push(c);
            i += 1;
        } else if i == s.len() - 1 {
            prefix = true;
            i += 1;
        } else if let Some((hi, lo)) = escape {
            out.push((hi * 16 + lo) as u8);
            i += 3;
        } else {
            ok = false;
        }
    }
    (ok, String::from_utf8_lossy(&out).into_owned(), prefix)
}

/// Appends KEY to OUT in the form a bracket of a key address holds it, the
/// inverse of key_decode_maybe: `%`, `]` and every control character are
/// written as `%` and two hex digits, and every other character as its UTF-8
/// bytes.
pub fn key_encode(key: &str, out: &mut String) {
    const HEX: &[u8; 16] = b"0123456789ABCDEF";
    for c in key.chars() {
        let b = c as u32;
        if c == '%' || c == ']' || b < 0x20 || b == 0x7f {
            out.push('%');
            out.push(char::from(HEX[(b >> 4) as usize]));
            out.push(char::from(HEX[(b & 15) as usize]));
        } else {
            out.push(c);
        }
    }
}

/// Returns the first key past every key that starts with PREFIX, the end of the
/// key range a prefix names, or an empty key, an open end, when no key follows
/// them all.  Keys sort by their UTF-8 bytes, which is the order of their code
/// points.  So the end is PREFIX with its trailing U+10FFFF dropped and its last
/// code point raised by one, past the surrogates.  An empty prefix, or one of
/// U+10FFFF alone, starts every key to the last.
pub fn key_prefix_end(prefix: &str) -> String {
    let kept = prefix.trim_end_matches('\u{10FFFF}');
    let mut ret = String::new();
    if let Some(last) = kept.chars().next_back() {
        ret.push_str(&kept[..kept.len() - last.len_utf8()]);
        // U+D800 is a surrogate and no char, so U+E000 follows U+D7FF
        ret.push(char::from_u32(last as u32 + 1).unwrap_or('\u{E000}'));
    }
    ret
}

/// Returns the longest prefix of LO that every key from LO up to HI, HI
/// excluded, starts with: the key address that names every key of the range.
/// An empty HI is an open end.  A prefix p covers the range when HI is at most
/// key_prefix_end(p), the first key past every key p starts.  So the range a
/// prefix read [p%] asks for gives p back, and a range of keys with nothing in
/// common gives the empty prefix, every key of the index.  The prefix ends on a
/// code point of LO.
pub fn key_range_prefix(lo: &str, hi: &str) -> String {
    let mut n = lo.len();
    let mut covered = false;
    while !covered {
        let end = key_prefix_end(&lo[..n]);
        covered = n == 0 || end.is_empty() || (!hi.is_empty() && end.as_str() >= hi);
        if !covered {
            n -= lo[..n].chars().next_back().map_or(0, char::len_utf8);
        }
    }
    lo[..n].to_string()
}

/// Splits SPEC, a stream address, and returns false when its key part is
/// malformed, then NAME, the path it names, then RANGE, the position range
/// after its `@`, then KEYSPEC, the keys it names.  The grammar is
///
/// ```text
/// <path>[@<range>]
/// <path>[@<range>][:<index>][<key>]
/// <path>[@<range>][:<index>][<prefix>%]
/// <path>[@<range>][:<index>][<beg>]..[<end>]
/// <path>[@<range>][:<index>][<key>|<prefix>%]@<histrange>
/// ```
///
/// A path holds none of `@`, `:` and `[`, so the first of them ends it, and a
/// range holds neither `:` nor `[`, so the first of those ends the range.  A
/// range ahead of a key part comes back with the rest of the address, and every
/// reader refuses it, since a key names no position.  A bracket runs to
/// the first `]` after its `[` and holds one key, encoded (key_decode_maybe).
/// So it may hold `..`, `@` and `:` as they are, and a `]` or a `%` escaped.  A
/// bracket ending in `%` names every key that starts with what stands before
/// the `%`, and an empty bracket is the prefix of every key.  Around `..` the
/// two brackets bound a range, an empty one an open end, and neither may be a
/// prefix.  An @ after the key part names positions of each key's history, the
/// way an @ after a path names positions of a stream.  So `s[k]@-10..` is the
/// key's last ten values and `s:index[5]@-10..` the last ten records of id 5.
/// An address with no bracket names no keys, and an index named with no
/// bracket is malformed.
pub fn split_key_addr(spec: &str) -> (bool, String, String, Keyspec) {
    let end_path = spec.find(['@', ':', '[']).unwrap_or(spec.len());
    let name = spec[..end_path].to_string();
    let mut range = String::new();
    let mut keyspec = Keyspec::default();
    let mut rest = &spec[end_path..];
    let mut ok = true;
    if rest.starts_with('@') {
        let end_range = rest[1..].find([':', '[']).map_or(rest.len(), |i| i + 1);
        range = rest[1..end_range].to_string();
        rest = &rest[end_range..];
    }
    if !rest.is_empty() {
        if rest.starts_with(':') {
            let open = rest.find('[');
            ok = open.is_some_and(|i| i > 1);
            keyspec.index = rest[1..open.unwrap_or(rest.len())].to_string();
            rest = match open {
                Some(i) if ok => &rest[i..],
                _ => "",
            };
        }
        let close = rest.find(']').filter(|_| ok);
        ok = ok && rest.starts_with('[') && close.is_some_and(|i| i > 0);
        if let Some(close) = close.filter(|_| ok) {
            let beg = &rest[1..close];
            keyspec.keyed = true;
            (ok, keyspec.beg, keyspec.prefix) = key_decode_maybe(beg);
            rest = &rest[close + 1..];
            keyspec.range = rest.starts_with("..");
            keyspec.hist = !keyspec.range && rest.starts_with('@');
            keyspec.histrange = if keyspec.hist {
                rest[1..].to_string()
            } else {
                String::new()
            };
            rest = if keyspec.range {
                &rest[2..]
            } else if keyspec.hist {
                ""
            } else {
                rest
            };
            ok = ok && !(keyspec.range && keyspec.prefix);
            keyspec.prefix = keyspec.prefix || (beg.is_empty() && !keyspec.range);
        }
        if ok && !rest.is_empty() {
            let close = rest.find(']');
            ok = keyspec.range && rest.starts_with('[') && close == Some(rest.len() - 1);
            if ok {
                let (end_ok, end, endprefix) = key_decode_maybe(&rest[1..rest.len() - 1]);
                keyspec.end = end;
                ok = end_ok && !endprefix;
            }
        }
    }
    (ok, name, range, keyspec)
}

/// Returns the address of PATH followed by the key part KEYSPEC states, the
/// inverse of split_key_addr: each key encoded (key_encode), a prefix closed by
/// `%`, and the prefix of every key written `[]`.
pub fn key_addr_str(path: &str, keyspec: &Keyspec) -> String {
    let mut ret = String::new();
    ret.push_str(path);
    if !keyspec.index.is_empty() {
        ret.push(':');
        ret.push_str(&keyspec.index);
    }
    if keyspec.keyed {
        ret.push('[');
        key_encode(&keyspec.beg, &mut ret);
        ret.push_str(if keyspec.prefix && !keyspec.beg.is_empty() {
            "%]"
        } else {
            "]"
        });
    }
    if keyspec.range {
        ret.push_str("..");
    }
    if keyspec.range && !keyspec.end.is_empty() {
        ret.push('[');
        key_encode(&keyspec.end, &mut ret);
        ret.push(']');
    }
    if keyspec.hist {
        ret.push('@');
        ret.push_str(&keyspec.histrange);
    }
    ret
}

/// Returns the address of the keys of the stream PATH named by KEY: every key
/// that starts with KEY when PREFIX is set, and KEY alone when it is clear, with
/// KEY encoded (key_addr_str).  With FOLLOW the address follows those keys
/// (`@..`), and without it reads each one's newest record once.
pub fn make_key_addr(path: &str, key: &str, prefix: bool, follow: bool) -> String {
    let keyspec = Keyspec {
        keyed: true,
        beg: key.to_string(),
        prefix,
        hist: follow,
        histrange: if follow {
            "..".to_string()
        } else {
            String::new()
        },
        ..Keyspec::default()
    };
    key_addr_str(path, &keyspec)
}

/// Turns KEYSPEC, a key address, into the key range a reader asks for.  One key
/// is a range whose two ends are that key.  The committer reads such a range by
/// the index's own rule, cut to the index's width or taken as an id, and the
/// reader does not know which the index takes.  A prefix is the range from the
/// prefix to the first key past every key it starts (key_prefix_end), so the
/// empty prefix is the open range of every key the index holds.  A key's
/// history stays a read of that one key.
pub fn key_addr_range(keyspec: &mut Keyspec) {
    let point = keyspec.keyed && !keyspec.range && !keyspec.hist && !keyspec.prefix;
    let prefix = keyspec.keyed && !keyspec.hist && keyspec.prefix;
    if point {
        keyspec.end = keyspec.beg.clone();
    }
    if prefix {
        keyspec.end = key_prefix_end(&keyspec.beg);
        keyspec.prefix = false;
    }
    keyspec.range = keyspec.keyed && !keyspec.hist;
}

/// Reads INPUT, a decimal number, and returns whether INPUT holds one whose
/// value is at most MAX, then the value.  INPUT holds digits alone, so an empty
/// text, a sign, a space, a hex form or any byte after the digits makes it
/// malformed, and so does a value past MAX.  A range names a position in
/// decimal, and a reader that took `1x` as 1 or `1..2..3` as 1..2 would read a
/// range nobody wrote.
fn read_decimal_maybe(input: &str, max: i64) -> (bool, i64) {
    let mut ok = !input.is_empty();
    let mut out = 0;
    for c in input.bytes() {
        let digit = i64::from(c) - i64::from(b'0');
        ok = ok && c.is_ascii_digit() && out <= (max - digit) / 10;
        if ok {
            out = out * 10 + digit;
        }
    }
    (ok, out)
}

/// Returns A plus B, held at i64::MAX or i64::MIN where the sum would pass it.
/// A position near either end of the i64 range, `inf` taken as one message or
/// a base of i64::MAX with an offset, then resolves to the end it reached.
fn add_clamp(a: i64, b: i64) -> i64 {
    a.saturating_add(b)
}

/// Parses INPUT, one endpoint of a position range, and returns whether INPUT
/// is one, then the Seqexpr.  The forms are
///
/// ```text
/// <integer>                     absolute, base=N, off=0
/// -<integer>                    eof-relative shorthand: symbol=eof, off=-N
/// eof | inf                     symbol=eof/inf, base=0, off=0
/// eof('+'|'-')<integer>         symbol=eof, off=+/-N
/// inf('+'|'-')<integer>         refused (inf takes no offset)
/// <integer>('+'|'-')<integer>   symbol=abs, base=N, off=+/-M
/// ```
///
/// An integer is decimal digits alone (read_decimal_maybe).  A base reaches
/// i64::MAX and an offset the range of an i32, so `eof-2147483648` reads and
/// `eof+2147483648` is refused.  At most one '+' or '-' follows the optional
/// leading '-' of the eof shorthand.  INPUT is refused when it is empty, holds
/// a byte past a number, holds a number past its range, or takes any other
/// form.
pub fn seqexpr_parse_str(input: &str) -> (bool, Seqexpr) {
    let mut ok = !input.is_empty();
    let mut out = Seqexpr {
        symbol: Seqexpr::symbol_abs,
        base: 0,
        off: 0,
    };
    let leading_neg = ok && input.starts_with('-');
    if leading_neg {
        let n;
        (ok, n) = read_decimal_maybe(&input[1..], -i64::from(i32::MIN));
        if ok {
            out.symbol = Seqexpr::symbol_eof;
            out.off = (-n) as i32;
        }
    } else {
        // The operator splits <prefix> [('+'|'-') <offset>].  The scan skips
        // position 0, where a leading sign would stand, and takes the first
        // '+' or '-' after it.
        let op = (input.bytes().skip(1))
            .position(|c| c == b'+' || c == b'-')
            .map(|i| i + 1);
        let prefix = op.map_or(input, |op| &input[..op]);
        let offstr = op.map_or("", |op| &input[op + 1..]);
        if prefix == "eof" {
            out.symbol = Seqexpr::symbol_eof;
        } else if prefix == "inf" {
            out.symbol = Seqexpr::symbol_inf;
        } else {
            let (read_ok, n) = read_decimal_maybe(prefix, i64::MAX);
            ok = ok && read_ok;
            if ok {
                out.symbol = Seqexpr::symbol_abs;
                out.base = n;
            }
        }
        // apply the offset, when there is one
        if let Some(op) = op.filter(|_| ok) {
            let neg = input.as_bytes()[op] == b'-';
            let max = if neg {
                -i64::from(i32::MIN)
            } else {
                i64::from(i32::MAX)
            };
            let off_n;
            (ok, off_n) = read_decimal_maybe(offstr, max);
            ok = ok && out.symbol != Seqexpr::symbol_inf;
            if ok {
                out.off = (if neg { -off_n } else { off_n }) as i32;
            }
        }
    }
    (ok, out)
}

/// Parses a Msgrange from INPUT, and returns whether INPUT is one, then the
/// Msgrange.  The grammar, which txt/exe/x2read/README.md documents for the
/// reader:
///
/// ```text
/// ""              whole stream, [open, eof)
/// <seq>           single message @seq
/// <seq>..         [seq, inf), follow
/// ..<seq>         [open, seq)
/// <seq>..<seq>    [a, b)
/// ```
///
/// A range that states no left endpoint leaves it at the `open` symbol.  That
/// symbol resolves to the position the open answered with: zero for an
/// ordinary open, the checkpoint's position for a reference open.  The parser
/// reads no single-dash form `A-B` as a range.  It parses as a Seqexpr with a
/// negative offset under the single-message branch, so `A-B` means the one
/// message at A-B, not the interval [A,B).
pub fn msgrange_parse_str(input: &str) -> (bool, Msgrange) {
    let mut out = Msgrange {
        beg: Seqexpr {
            symbol: Seqexpr::symbol_open,
            base: 0,
            off: 0,
        },
        end: Seqexpr {
            symbol: Seqexpr::symbol_abs,
            base: 0,
            off: 0,
        },
        follow: false,
        single: false,
    };
    let mut ok = true;
    if input.is_empty() {
        // the empty range is [open, eof): the defaults, with end at eof
        out.end.symbol = Seqexpr::symbol_eof;
    } else {
        match input.find("..") {
            None => {
                // the single-message form
                (ok, out.beg) = seqexpr_parse_str(input);
                out.single = ok;
            }
            Some(sep) => {
                let left = &input[..sep];
                let right = &input[sep + 2..];
                if !left.is_empty() {
                    (ok, out.beg) = seqexpr_parse_str(left);
                }
                // An empty right endpoint is an open upper end, a follow.  So
                // is inf, which stays a synonym so that a -end:inf command
                // line still reads.  A left endpoint off the grammar leaves
                // the right one unread.
                if ok && right.is_empty() {
                    out.follow = true;
                    out.end.symbol = Seqexpr::symbol_inf;
                } else if ok {
                    (ok, out.end) = seqexpr_parse_str(right);
                    out.follow = ok && out.end.symbol == Seqexpr::symbol_inf;
                }
            }
        }
    }
    (ok, out)
}

/// Returns the position E names against CURRENT_EOF and OPEN_BEG.  inf is
/// i64::MAX.  eof+/-off is current_eof + off, and open+/-off is open_beg + off,
/// each sum held inside the i64 range (add_clamp).  The floor of 0 is
/// msgrange_resolve's job, since it depends on which endpoint E is.
fn resolve_seqexpr(e: &Seqexpr, current_eof: i64, open_beg: i64) -> i64 {
    match e.symbol {
        Seqexpr::symbol_abs => add_clamp(e.base, i64::from(e.off)),
        Seqexpr::symbol_eof => add_clamp(current_eof, i64::from(e.off)),
        Seqexpr::symbol_open => add_clamp(open_beg, i64::from(e.off)),
        _ => i64::MAX,
    }
}

/// Resolves R's symbolic endpoints to absolute positions, and returns them as
/// BEG_SEQ and END_SEQ.  CURRENT_EOF is the stream's current end, and OPEN_BEG
/// the position at which the open that matched this stream says to start.
///
/// OPEN_BEG makes a resume work through the same range grammar every other
/// read uses.  A reader that names a group's reference (`/cut/x/cut^`) states
/// no left endpoint of its own.  The checkpoint states it, and the open-ack
/// carries the component's position per stream.  So an unstated left endpoint
/// resolves to OPEN_BEG.  An ordinary open says nothing about a position and
/// answers zero, so it resolves the left endpoint to the beginning of the
/// stream.
///
/// A negative position clamps to 0.  A single message ends at beg+1, held at
/// i64::MAX.  A follow ends at i64::MAX, which tells the caller that the range
/// has no upper bound.
pub fn msgrange_resolve(r: &Msgrange, current_eof: i64, open_beg: i64) -> (i64, i64) {
    let beg_seq = resolve_seqexpr(&r.beg, current_eof, open_beg).max(0);
    let end_seq = if r.single {
        add_clamp(beg_seq, 1)
    } else if r.follow {
        i64::MAX
    } else {
        resolve_seqexpr(&r.end, current_eof, open_beg).max(0)
    };
    (beg_seq, end_seq)
}

/// Returns true when KEYSPEC follows its key or prefix: its window after the
/// key part is `..`, open at both ends, as in `s[k]@..` and `s[p%]@..`.  A
/// follow reads each key's newest value, then each newer value as it lands,
/// and never ends.  Every other window reads the key's history once:
/// `s[k]@-10..` its last ten values, `s[k]@..eof` every value it holds.
pub fn key_follow_q(keyspec: &Keyspec) -> bool {
    keyspec.hist && {
        let (ok, range) = msgrange_parse_str(&keyspec.histrange);
        ok && range.follow && range.beg.symbol == Seqexpr::symbol_open
    }
}

/// Returns whether RANGE names a window of a key's history, then LASTN, START
/// and END, the window in the form an index-record read takes it.  The window
/// is the newest LASTN entries, or the whole history when it is 0.  It runs
/// from index seq START on and before END, or to the end when END is 0.  An
/// empty RANGE is every value, and `N` is the one at N.  `N..M` is those from N
/// up to M, `..M` those before M, `-N..` and `eof-N..` the newest N, and
/// `eof-1` the newest.  A range whose end the history's own eof decides
/// elsewhere, such as `eof-5..eof-2`, needs the eof the reader does not have.
/// The function refuses it, and one that follows the history past its end.  A
/// window `N..M` whose end is at or before its start names nothing, and is refused
/// too.  An end of 0 would otherwise read as the open end it means on the
/// wire, so `@..0` would read every value.
pub fn key_hist_window_maybe(range: &str) -> (bool, u64, u64, u64) {
    let (mut ok, r) = if range.is_empty() {
        (true, Msgrange::default())
    } else {
        msgrange_parse_str(range)
    };
    let beg_abs = r.beg.symbol == Seqexpr::symbol_abs;
    let beg_eof = r.beg.symbol == Seqexpr::symbol_eof;
    let beg_open = r.beg.symbol == Seqexpr::symbol_open;
    let end_abs = r.end.symbol == Seqexpr::symbol_abs;
    let end_open = r.end.symbol == Seqexpr::symbol_inf
        || (r.end.symbol == Seqexpr::symbol_eof && r.end.off == 0);
    let beg_abs_seq = add_clamp(r.beg.base, i64::from(r.beg.off)).max(0);
    let mut lastn = 0;
    let mut start = 0;
    let mut end = 0;
    if !ok || range.is_empty() {
        // malformed, or every value
    } else if r.single && beg_abs {
        start = beg_abs_seq as u64;
        end = add_clamp(beg_abs_seq, 1) as u64;
    } else if r.single && beg_eof {
        ok = r.beg.off == -1;
        lastn = if ok { 1 } else { 0 };
    } else if r.single {
        ok = false;
    } else if beg_eof {
        ok = r.beg.off < 0 && end_open;
        lastn = if ok {
            (-i64::from(r.beg.off)) as u64
        } else {
            0
        };
    } else if beg_abs || beg_open {
        start = if beg_abs { beg_abs_seq as u64 } else { 0 };
        end = if end_abs {
            add_clamp(r.end.base, i64::from(r.end.off)).max(0) as u64
        } else {
            0
        };
        ok = end_open || (end_abs && end > start);
    } else {
        ok = false;
    }
    (ok, lastn, start, end)
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Returns "Y" for true and "N" for false, as the C++ tests print a bool.
    fn yn(b: bool) -> &'static str {
        if b { "Y" } else { "N" }
    }

    /// Returns the address SPEC parsed by split_key_addr, printed as the C++
    /// test's KeyAddrResult prints it: ok, name, range and the key part.
    fn key_addr_result(spec: &str) -> String {
        let (ok, name, range, k) = split_key_addr(spec);
        format!(
            "ok:{} name:{name} range:{range} keyed:{} index:{} beg:{} prefix:{} end:{} range:{}",
            yn(ok),
            yn(k.keyed),
            k.index,
            k.beg,
            yn(k.prefix),
            k.end,
            yn(k.range)
        )
    }

    /// Returns the Keyspec of SPEC, which split_key_addr must take.
    fn keyspec_of(spec: &str) -> (String, Keyspec) {
        let (ok, name, _, keyspec) = split_key_addr(spec);
        assert!(ok, "{spec} refused");
        (name, keyspec)
    }

    /// Split stream addresses with split_key_addr, and print them back with
    /// key_addr_str, case for case as unittest_lib_x2prot_KeyAddr does:
    /// 1. Split addresses with a key, a prefix, a key range, a declared index, a
    ///    position range ahead of the key part and a history window after it.
    /// 2. Check that a bracket holds one key up to its first `]`, so `..`, `@`
    ///    and `:` inside it belong to the key.
    /// 3. Check that a bracket ending in `%` and an empty bracket are prefixes,
    ///    and that `%` and two hex digits decode to one byte, a zero byte
    ///    included.
    /// 4. Check that an unclosed bracket, junk after the last bracket, a bad
    ///    escape and a prefix around `..` are malformed.
    /// 5. Check that key_addr_str encodes `%`, `]` and control characters,
    ///    closes a prefix with `%`, and writes the prefix of every key as `[]`.
    /// 6. Check that key_follow_q holds for the window `..` and for no other.
    #[test]
    fn key_addr() {
        let cases = [
            (
                "/public/kv",
                "ok:Y name:/public/kv range: keyed:N index: beg: prefix:N end: range:N",
            ),
            (
                "/public/kv@5..9",
                "ok:Y name:/public/kv range:5..9 keyed:N index: beg: prefix:N end: range:N",
            ),
            (
                "/public/kv[orders:1]",
                "ok:Y name:/public/kv range: keyed:Y index: beg:orders:1 prefix:N end: range:N",
            ),
            (
                "/public/kv[]",
                "ok:Y name:/public/kv range: keyed:Y index: beg: prefix:Y end: range:N",
            ),
            (
                "/public/kv[a..x]..[b]",
                "ok:Y name:/public/kv range: keyed:Y index: beg:a..x prefix:N end:b range:Y",
            ),
            (
                "/public/kv[a]..",
                "ok:Y name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:Y",
            ),
            (
                "/public/kv[]..[b]",
                "ok:Y name:/public/kv range: keyed:Y index: beg: prefix:N end:b range:Y",
            ),
            (
                "/fraud/tx:card[5]..[9]",
                "ok:Y name:/fraud/tx range: keyed:Y index:card beg:5 prefix:N end:9 range:Y",
            ),
            (
                "/sys/cmd[x2db.acl:/cut@all]",
                "ok:Y name:/sys/cmd range: keyed:Y index: beg:x2db.acl:/cut@all prefix:N end: range:N",
            ),
            (
                "/sys/cmd@..eof[x2db.path:]",
                "ok:Y name:/sys/cmd range:..eof keyed:Y index: beg:x2db.path: prefix:N end: range:N",
            ),
            (
                "/public/kv[a",
                "ok:N name:/public/kv range: keyed:N index: beg: prefix:N end: range:N",
            ),
            (
                "/public/kv[a]x",
                "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N",
            ),
            (
                "/public/kv[a]..[b]x",
                "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:Y",
            ),
            (
                "/fraud/tx:card",
                "ok:N name:/fraud/tx range: keyed:N index:card beg: prefix:N end: range:N",
            ),
            (
                "/sys/cmd[x2db.%]",
                "ok:Y name:/sys/cmd range: keyed:Y index: beg:x2db. prefix:Y end: range:N",
            ),
            (
                "/sys/cmd:kv[x2db.x2node:%]",
                "ok:Y name:/sys/cmd range: keyed:Y index:kv beg:x2db.x2node: prefix:Y end: range:N",
            ),
            (
                "/public/kv[%]",
                "ok:Y name:/public/kv range: keyed:Y index: beg: prefix:Y end: range:N",
            ),
            (
                "/public/kv[a%25b]",
                "ok:Y name:/public/kv range: keyed:Y index: beg:a%b prefix:N end: range:N",
            ),
            (
                "/public/kv[a%5Db]",
                "ok:Y name:/public/kv range: keyed:Y index: beg:a]b prefix:N end: range:N",
            ),
            (
                "/public/kv[a%5db%]",
                "ok:Y name:/public/kv range: keyed:Y index: beg:a]b prefix:Y end: range:N",
            ),
            (
                "/public/kv[a%5]",
                "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N",
            ),
            (
                "/public/kv[a%zz]",
                "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N",
            ),
            (
                "/public/kv[a%]..[b]",
                "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:Y end: range:Y",
            ),
            (
                "/public/kv[a]..[b%]",
                "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end:b range:Y",
            ),
        ];
        for (spec, want) in cases {
            assert_eq!(key_addr_result(spec), want, "{spec}");
        }
        let (name, keyspec) = keyspec_of("/fraud/tx:card[5]..[9]");
        assert_eq!(key_addr_str(&name, &keyspec), "/fraud/tx:card[5]..[9]");
        // an @ after one key names positions of that key's history
        let (name, keyspec) = keyspec_of("/public/kv[a@b]@-10..");
        assert!(keyspec.hist);
        assert_eq!(keyspec.histrange, "-10..");
        assert_eq!(keyspec.beg, "a@b");
        assert_eq!(key_addr_str(&name, &keyspec), "/public/kv[a@b]@-10..");
        // and after an id of a named index, positions of that id's records
        let (name, keyspec) = keyspec_of("/public/users:all[5]@-3..");
        assert!(keyspec.hist);
        assert_eq!(keyspec.index, "all");
        assert_eq!(keyspec.beg, "5");
        assert_eq!(keyspec.histrange, "-3..");
        assert_eq!(key_addr_str(&name, &keyspec), "/public/users:all[5]@-3..");
        assert_eq!(
            key_addr_result("/public/users:all[5]..[9]@-3.."),
            "ok:N name:/public/users range: keyed:Y index:all beg:5 prefix:N end: range:Y"
        );
        // a prefix takes a history window too, and prints back with its %
        let (name, keyspec) = keyspec_of("/sys/cmd[x2db.x2node:%]@-1..");
        assert!(keyspec.hist);
        assert!(keyspec.prefix);
        assert_eq!(
            key_addr_str(&name, &keyspec),
            "/sys/cmd[x2db.x2node:%]@-1.."
        );
        let (name, keyspec) = keyspec_of("/public/kv[%]");
        assert_eq!(key_addr_str(&name, &keyspec), "/public/kv[]");
        let (name, keyspec) = keyspec_of("/public/kv[a%25b%5D]..[c%5d]");
        assert_eq!(
            key_addr_str(&name, &keyspec),
            "/public/kv[a%25b%5D]..[c%5D]"
        );
        let keyspec = Keyspec {
            keyed: true,
            beg: "a\u{1}b".to_string(),
            ..Keyspec::default()
        };
        assert_eq!(key_addr_str("/public/kv", &keyspec), "/public/kv[a%01b]");
        // a binary key, zero bytes included, decodes whole and prints back
        let (_, keyspec) = keyspec_of("/public/kv[%00%01%00%0Eg%00]");
        assert_eq!(keyspec.beg, "\0\u{1}\0\u{e}g\0");
        assert_eq!(
            key_addr_str("/public/kv", &keyspec),
            "/public/kv[%00%01%00%0Eg%00]"
        );
        // the window .. follows; every other window, and none, reads once
        for (spec, want) in [
            ("/sys/cmd[x2db.x2node:%]@..", true),
            ("/public/kv[a]@..", true),
            ("/public/kv[a]@-1..", false),
            ("/public/kv[a]@..eof", false),
            ("/public/kv[a]@", false),
            ("/public/kv[a]", false),
        ] {
            assert_eq!(key_follow_q(&keyspec_of(spec).1), want, "{spec}");
        }
        assert_eq!(
            make_key_addr("/sys/cmd", "x2db.x2node:", true, true),
            "/sys/cmd[x2db.x2node:%]@.."
        );
        assert_eq!(
            make_key_addr("/public/kv", "a]", false, false),
            "/public/kv[a%5D]"
        );
    }

    /// Decode and encode keys that hold characters past ASCII, and check that
    /// a key is its UTF-8 text:
    /// 1. Check that the escapes of the UTF-8 bytes of a character decode to
    ///    that character, and that the character as it is decodes the same.
    /// 2. Check that an escaped byte that is no part of a UTF-8 character
    ///    decodes to U+FFFD.
    /// 3. Check that key_encode writes a character past ASCII as it is.
    #[test]
    fn key_is_utf8_text() {
        assert_eq!(
            key_decode_maybe("%C3%A9t%C3%A9"),
            (true, "été".to_string(), false)
        );
        assert_eq!(key_decode_maybe("été%"), (true, "été".to_string(), true));
        assert_eq!(
            key_decode_maybe("a%FFb"),
            (true, "a\u{FFFD}b".to_string(), false)
        );
        let mut out = String::new();
        key_encode("é]\u{7f}\u{80}", &mut out);
        assert_eq!(out, "é%5D%7F\u{80}");
    }

    /// Returns the key range a reader asks for at the address SPEC, printed as
    /// the C++ test's KeyAddrRangeResult prints it: beg:<key> end:<key>
    /// range:<bool>, with a zero byte in the end key shown as \0.
    fn key_addr_range_result(spec: &str) -> String {
        let (_, mut keyspec) = keyspec_of(spec);
        key_addr_range(&mut keyspec);
        format!(
            "beg:{} end:{} range:{}",
            keyspec.beg,
            keyspec.end.replace('\0', "\\0"),
            yn(keyspec.range)
        )
    }

    /// Turn key addresses into the key ranges a reader asks for, case for case
    /// as unittest_lib_x2prot_KeyAddrRange does, and check that:
    /// 1. One key is a range whose two ends are that key, for a declared
    ///    index's id as for a key string, since only the committer knows which
    ///    rule the index reads it by.
    /// 2. A prefix is the range from the prefix to the first key past it, and
    ///    the empty prefix the open range of every key.
    /// 3. A key's history, an id's or a prefix's included, stays a history
    ///    read.
    /// 4. key_prefix_end drops trailing U+10FFFF, the C++ test's 0xff, and a
    ///    prefix of U+10FFFF alone has an open end.  It steps over the
    ///    surrogates.
    /// 5. key_range_prefix gives back the prefix of a prefix read's range, the
    ///    common prefix of a range inside one prefix, and the empty prefix for
    ///    a range whose keys share none or whose end is open.
    #[test]
    fn key_addr_range_cases() {
        let cases = [
            ("/fraud/tx:card[5]", "beg:5 end:5 range:Y"),
            ("/fraud/tx:card[]", "beg: end: range:Y"),
            ("/fraud/tx:card[5]..[9]", "beg:5 end:9 range:Y"),
            ("/public/kv[]", "beg: end: range:Y"),
            ("/public/kv[a]", "beg:a end:a range:Y"),
            ("/public/kv[a]..[m]", "beg:a end:m range:Y"),
            ("/public/kv[a]@-2..", "beg:a end: range:N"),
            ("/fraud/tx:card[5]@-2..", "beg:5 end: range:N"),
            ("/public/kv[ab%]", "beg:ab end:ac range:Y"),
            ("/public/kv[%]", "beg: end: range:Y"),
            ("/public/kv[ab%]@-1..", "beg:ab end: range:N"),
        ];
        for (spec, want) in cases {
            assert_eq!(key_addr_range_result(spec), want, "{spec}");
        }
        assert_eq!(key_prefix_end("a\u{10FFFF}\u{10FFFF}"), "b");
        assert_eq!(key_prefix_end("\u{10FFFF}"), "");
        assert_eq!(key_prefix_end(""), "");
        assert_eq!(key_prefix_end("a\u{D7FF}"), "a\u{E000}");
        assert_eq!(key_range_prefix("user/", "user0"), "user/");
        let end = key_prefix_end("x2db.token:");
        assert_eq!(key_range_prefix("x2db.token:", &end), "x2db.token:");
        assert_eq!(key_range_prefix("user/1", "user/5"), "user/");
        assert_eq!(key_range_prefix("ab\u{10FFFF}", "ac"), "ab\u{10FFFF}");
        assert_eq!(key_range_prefix("a", "m"), "");
        assert_eq!(key_range_prefix("user/", ""), "");
        assert_eq!(key_range_prefix("", ""), "");
    }

    /// Map windows of a key's history onto the newest LASTN entries, or the
    /// whole history, from START on and before END, case for case as
    /// unittest_lib_x2prot_KeyHistWindow does.  Check that every form a reader
    /// can place maps onto those three, and that one whose end only the
    /// history's own eof could place is refused.
    #[test]
    fn key_hist_window() {
        let cases = [
            ("", Some((0, 0, 0))),
            ("3", Some((0, 3, 4))),
            ("1..3", Some((0, 1, 3))),
            ("2..", Some((0, 2, 0))),
            ("-10..", Some((10, 0, 0))),
            ("eof-1", Some((1, 0, 0))),
            ("eof-5..eof-2", None),
            ("eof-3", None),
            ("..3", Some((0, 0, 3))),
            ("..0", None),
            ("2..0", None),
            ("5..3", None),
            ("eof-2147483648..", Some((2147483648, 0, 0))),
            ("eof+3..", None),
            (
                "9223372036854775807+5",
                Some((0, i64::MAX as u64, i64::MAX as u64)),
            ),
            ("3x", None),
        ];
        for (range, want) in cases {
            let (ok, lastn, start, end) = key_hist_window_maybe(range);
            assert_eq!(ok.then_some((lastn, start, end)), want, "{range:?}");
        }
        // a refused window leaves lastn 0
        assert_eq!(key_hist_window_maybe("eof-3").1, 0);
        assert_eq!(key_hist_window_maybe("eof+3..").1, 0);
    }

    /// Returns the Msgrange IN, which msgrange_parse_str must take.
    fn parsed(input: &str) -> Msgrange {
        let (ok, r) = msgrange_parse_str(input);
        assert!(ok, "{input:?} refused");
        r
    }

    /// Returns the Seqexpr of SYMBOL, BASE and OFF.
    fn expr(symbol: u8, base: i64, off: i32) -> Seqexpr {
        Seqexpr { symbol, base, off }
    }

    /// Parse every production of the range grammar and resolve it, case for
    /// case as unittest_lib_x2cli_MsgrangeParse does:
    /// 1. Parse each form, and check its endpoints and its single and follow
    ///    flags.
    /// 2. Check that malformed text is refused: a bare @, inf with an offset,
    ///    junk, an offset operator with no digits after it, a byte after a
    ///    number, a sign the grammar has no place for, a hex form, a space, a
    ///    base past i64::MAX and an offset past the range of an i32.
    /// 3. Check that a base of i64::MAX reads, and an offset of i32::MIN or
    ///    i32::MAX.
    /// 4. Resolve forms against an ordinary open, which answers zero, and
    ///    check the positions, a negative one clamped to 0 and a sum past the
    ///    i64 range held at i64::MAX.
    /// 5. Resolve forms against a reference open that answered 40, and check
    ///    that a range with no left endpoint starts there, while a stated left
    ///    endpoint wins in either direction.
    #[test]
    fn msgrange_parse() {
        let (abs, eof, inf, open) = (
            Seqexpr::symbol_abs,
            Seqexpr::symbol_eof,
            Seqexpr::symbol_inf,
            Seqexpr::symbol_open,
        );
        // the empty range is the whole stream, [open, eof)
        let r = parsed("");
        assert!(!r.single && !r.follow);
        assert_eq!((r.beg, r.end), (expr(open, 0, 0), expr(eof, 0, 0)));
        let r = parsed("10");
        assert!(r.single);
        assert_eq!(r.beg, expr(abs, 10, 0));
        let r = parsed("-5");
        assert!(r.single);
        assert_eq!(r.beg, expr(eof, 0, -5));
        let r = parsed("eof");
        assert!(r.single);
        assert_eq!(r.beg, expr(eof, 0, 0));
        assert_eq!(parsed("eof+10").beg, expr(eof, 0, 10));
        assert_eq!(parsed("100-5").beg, expr(abs, 100, -5));
        let r = parsed("10..20");
        assert!(!r.single && !r.follow);
        assert_eq!((r.beg, r.end), (expr(abs, 10, 0), expr(abs, 20, 0)));
        let r = parsed("100..");
        assert!(r.follow);
        assert_eq!((r.beg, r.end), (expr(abs, 100, 0), expr(inf, 0, 0)));
        assert!(parsed("100..inf").follow);
        let r = parsed("..20");
        assert!(!r.follow);
        assert_eq!((r.beg, r.end), (expr(open, 0, 0), expr(abs, 20, 0)));
        let r = parsed("..");
        assert!(r.follow);
        assert_eq!(r.beg, expr(open, 0, 0));
        let r = parsed("eof..");
        assert!(r.follow);
        assert_eq!(r.beg, expr(eof, 0, 0));
        let r = parsed("-20..-10");
        assert_eq!((r.beg, r.end), (expr(eof, 0, -20), expr(eof, 0, -10)));
        let r = parsed("10..eof+10");
        assert_eq!((r.beg, r.end), (expr(abs, 10, 0), expr(eof, 0, 10)));
        for input in ["@", "inf+1", "abc", "10..abc", "0-", "0+", "eof-", "0-..10"] {
            assert!(!msgrange_parse_str(input).0, "{input:?} taken");
        }
        // a number is decimal digits alone
        for input in [
            "1x", "1..2..3", "eof+10-5", "-", "..-", "--5", "+5", "eof++5", "0x10", " 5", "5 ",
        ] {
            assert!(!msgrange_parse_str(input).0, "{input:?} taken");
        }
        // a base reaches i64::MAX, and an offset the range of an i32
        assert_eq!(parsed("9223372036854775807").beg, expr(abs, i64::MAX, 0));
        assert_eq!(parsed("eof-2147483648").beg, expr(eof, 0, i32::MIN));
        assert_eq!(parsed("-2147483648").beg, expr(eof, 0, i32::MIN));
        assert_eq!(parsed("eof+2147483647").beg, expr(eof, 0, i32::MAX));
        for input in [
            "9223372036854775808",
            "99999999999999999999",
            "-2147483649",
            "eof+2147483648",
            "eof-4294967297",
        ] {
            assert!(!msgrange_parse_str(input).0, "{input:?} taken");
        }
        let resolve = [
            ("", 100, 0, 0, 100),
            ("0..10", 100, 0, 0, 10),
            ("eof", 100, 0, 100, 101),
            ("-10", 100, 0, 90, 91),
            ("-10..eof", 100, 0, 90, 100),
            ("-20..-10", 100, 0, 80, 90),
            ("10..eof+10", 100, 0, 10, 110),
            ("100..", 50, 0, 100, i64::MAX),
            ("100..inf", 50, 0, 100, i64::MAX),
            ("..50", 100, 0, 0, 50),
            ("-100", 5, 0, 0, 1),
            // a sum past the i64 range holds at i64::MAX
            ("inf", 100, 0, i64::MAX, i64::MAX),
            ("9223372036854775807", 100, 0, i64::MAX, i64::MAX),
            ("9223372036854775807+5", 100, 0, i64::MAX, i64::MAX),
            ("eof+2147483647", i64::MAX - 1, 0, i64::MAX, i64::MAX),
            ("", 100, 40, 40, 100),
            ("..", 100, 40, 40, i64::MAX),
            ("..90", 100, 40, 40, 90),
            ("10..", 100, 40, 10, i64::MAX),
            ("60..", 100, 40, 60, i64::MAX),
            ("eof..", 100, 40, 100, i64::MAX),
            ("50", 100, 40, 50, 51),
        ];
        for (input, eof, open_beg, beg, end) in resolve {
            let r = parsed(input);
            assert_eq!(
                msgrange_resolve(&r, eof, open_beg),
                (beg, end),
                "{input:?} at {open_beg}"
            );
        }
    }

    /// Resolve every position range form the x2read README defines, the
    /// cases rsx2read tested before it took the range from here:
    /// 1. Resolve each form against an open that answered start 0 and eof 30,
    ///    and check the positions it comes back as.
    /// 2. Resolve the forms that leave the left endpoint out against an open
    ///    that answered start 3.
    /// 3. Check that split_stream_spec splits at the first `@`.
    /// 4. Check that each form off the grammar is refused.
    #[test]
    fn msgrange_resolves_every_form() {
        let tail = i64::MAX;
        let cases = [
            ("7", 0, 7, 8),
            ("0..2", 0, 0, 2),
            ("..5", 0, 0, 5),
            ("1..eof", 0, 1, 30),
            ("..eof", 0, 0, 30),
            ("..", 0, 0, tail),
            ("3..", 0, 3, tail),
            ("3..inf", 0, 3, tail),
            ("eof..", 0, 30, tail),
            ("eof..eof+4", 0, 30, 34),
            ("-5..eof", 0, 25, 30),
            ("-20..-10", 0, 10, 20),
            ("1..eof+3", 0, 1, 33),
            ("eof-1", 0, 29, 30),
            ("5+2..eof-2", 0, 7, 28),
            ("-50..eof", 0, 0, 30),
            ("..5", 3, 3, 5),
            ("..", 3, 3, tail),
        ];
        for (input, start, beg, end) in cases {
            let r = parsed(input);
            assert_eq!(
                msgrange_resolve(&r, 30, start),
                (beg, end),
                "{input} at start {start}"
            );
        }
        assert_eq!(
            split_stream_spec("/t/a@1..eof@x"),
            ("/t/a".to_string(), "1..eof@x".to_string())
        );
        assert_eq!(
            split_stream_spec("/t/a"),
            ("/t/a".to_string(), String::new())
        );
        for input in ["x..y", "inf+3", "5..eof+", "eof+x"] {
            assert!(!msgrange_parse_str(input).0, "{input} taken");
        }
    }
}
