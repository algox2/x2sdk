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
// Target: rsalgo_lib (custom) -- The Rust port of the part of algo_lib that the Rust tools share
// Source: rs/algo_lib/src/lib.rs
//

//! The part of the C++ algo_lib that the Rust tools share.  A tool reads a line
//! of ssim as a [`Tuple`] and prints an attribute with [`keyval`], and it prints
//! a double and an algo.UnTime with [`double`] and [`untime`], so every line a
//! Rust tool prints reads as the C++ tool's line does.

use std::ffi::{c_char, c_int, c_long};
use std::time::{SystemTime, UNIX_EPOCH};

/// An ssim tuple, as algo::Tuple holds one: the head, which is the value of its
/// first word, and the name:value attributes after it, in order.  A name may
/// repeat, as the istream attributes of an x2bench open do.
#[derive(Debug, Default, PartialEq)]
pub struct Tuple {
    pub head: String,
    pub attrs: Vec<(String, String)>,
}

impl Tuple {
    /// Returns the tuple that LINE holds, read as algo::Tuple_ReadStrptr reads
    /// one.  A word is a name and a value joined by a colon, or a value alone,
    /// and either part may be quoted with `"` or `'`.  The first word is the
    /// head.  Reading stops at a `#` outside a quote and at a word it can not
    /// start, and an unterminated quote takes the rest of the line.
    pub fn read(line: &str) -> Tuple {
        let s = line.as_bytes();
        let mut ret = Tuple::default();
        let mut first = true;
        let mut i = skip_ws(s, 0);
        while i < s.len() && s[i] != b'#' {
            let (mut value, mut end) = read_word(s, i, false);
            let mut name = String::new();
            if s.get(end) == Some(&b':') {
                name = value;
                (value, end) = read_word(s, end + 1, true);
            }
            if end == i {
                break;
            }
            if first {
                ret.head = value;
            } else {
                ret.attrs.push((name, value));
            }
            first = false;
            i = skip_ws(s, end);
        }
        ret
    }

    /// Returns the value of the first attribute named KEY, or "".
    pub fn get(&self, key: &str) -> &str {
        self.attrs
            .iter()
            .find(|(k, _)| k == key)
            .map_or("", |(_, v)| v.as_str())
    }
}

/// Returns the index of the first byte of S from I on that is not white space.
fn skip_ws(s: &[u8], mut i: usize) -> usize {
    while s.get(i).is_some_and(u8::is_ascii_whitespace) {
        i += 1;
    }
    i
}

/// Reads the C escape of S whose first byte, the one after the backslash, is at
/// I, as algo::UnescapeC does, and returns the byte it stands for with the index
/// after it: `\a \b \f \n \r \t \v`, up to three octal digits, or `x` and up to
/// two hex digits.  Any other byte stands for itself.  Returns None for an `x`
/// with no hex digit and for a backslash at the end of S.
fn unescape(s: &[u8], i: usize) -> Option<(u8, usize)> {
    let digits = |from: usize, max: usize, radix: u32| {
        let mut n = 0u32;
        let mut j = from;
        while let Some(d) = s
            .get(j)
            .filter(|_| j < from + max)
            .and_then(|&c| char::from(c).to_digit(radix))
        {
            n = n * radix + d;
            j += 1;
        }
        (j > from).then_some((n as u8, j))
    };
    let simple = |c: u8| (c, i + 1);
    match *s.get(i)? {
        b'a' => Some(simple(0x07)),
        b'b' => Some(simple(0x08)),
        b'f' => Some(simple(0x0c)),
        b'n' => Some(simple(b'\n')),
        b'r' => Some(simple(b'\r')),
        b't' => Some(simple(b'\t')),
        b'v' => Some(simple(0x0b)),
        b'x' | b'X' => digits(i + 1, 2, 16),
        b'0'..=b'7' => digits(i, 3, 8),
        c => Some(simple(c)),
    }
}

/// Reads one word of S at byte I, as algo::cstring_ReadCmdarg does, and returns
/// it with the index after it.  A quoted word ends at its closing quote, and a
/// backslash inside it escapes the next character as in C (unescape).  A raw
/// newline or a bad escape inside a quoted word ends the word and the line.  A
/// bare word ends at white space or a bracket, and a bare name, which VALUE
/// false asks for, also at a colon.
fn read_word(s: &[u8], mut i: usize, value: bool) -> (String, usize) {
    let mut ret = Vec::new();
    match s.get(i) {
        Some(&q) if q == b'"' || q == b'\'' => {
            i += 1;
            while let Some(&c) = s.get(i) {
                i += 1;
                if c == q {
                    break;
                } else if c == b'\n' || c == b'\r' {
                    i = s.len();
                } else if c == b'\\' {
                    match unescape(s, i) {
                        Some((e, next)) => {
                            ret.push(e);
                            i = next;
                        }
                        None => i = s.len(),
                    }
                } else {
                    ret.push(c);
                }
            }
        }
        _ => {
            let stop = |c: u8| b"[]{}()\t \r\n".contains(&c) || (!value && c == b':');
            while let Some(&c) = s.get(i).filter(|&&c| !stop(c)) {
                ret.push(c);
                i += 1;
            }
        }
    }
    (String::from_utf8_lossy(&ret).into_owned(), i.min(s.len()))
}

/// Returns KEY and VALUE as algo::PrintAttrSpace prints an attribute: two
/// spaces, the key, a colon, and the value as ssim.
pub fn keyval(key: &str, value: &str) -> String {
    format!("  {key}:{}", ssim_val(value))
}

/// Returns S as an ssim value, printed as algo::strptr_PrintSsim prints it:
/// bare when it holds only the characters ssim reads unquoted, quoted with C
/// escapes otherwise.
pub fn ssim_val(s: &str) -> String {
    let bare = !s.is_empty()
        && s.bytes()
            .all(|c| c.is_ascii_alphanumeric() || b"_;&*^%$@.!:,+/-".contains(&c));
    if bare {
        return s.to_string();
    }
    // the quote that fewer characters of S need escaped, " on a tie
    let bias: i64 = s
        .chars()
        .map(|c| match c {
            '\'' => 1,
            '"' => -1,
            _ => 0,
        })
        .sum();
    let quote = if bias >= 0 { '"' } else { '\'' };
    let mut ret = String::with_capacity(s.len() + 2);
    ret.push(quote);
    for c in s.chars() {
        match c {
            '\n' => ret.push_str("\\n"),
            '\t' => ret.push_str("\\t"),
            '\r' => ret.push_str("\\r"),
            '\\' => ret.push_str("\\\\"),
            c if c == quote => {
                ret.push('\\');
                ret.push(c);
            }
            c if (c as u32) < 32 || c as u32 == 127 => ret.push_str(&format!("\\{:03o}", c as u32)),
            c => ret.push(c),
        }
    }
    ret.push(quote);
    ret
}

/// Returns the 16 bytes V as algo::Uuid_Print prints an algo.Uuid: lowercase
/// hex in the groups 8-4-4-4-12, joined by dashes.
pub fn uuid(v: &[u8; 16]) -> String {
    let h: String = v.iter().map(|b| format!("{b:02x}")).collect();
    format!(
        "{}-{}-{}-{}-{}",
        &h[0..8],
        &h[8..12],
        &h[12..16],
        &h[16..20],
        &h[20..32]
    )
}

/// Returns the 16 bytes TEXT holds as hex, as algo::Uuid_ReadStrptrMaybe reads
/// them: 16 pairs of hex digits, with a dash allowed before any pair, and
/// nothing after the last pair.  Returns None for any other text.
pub fn read_uuid(text: &str) -> Option<[u8; 16]> {
    let s = text.as_bytes();
    let mut ret = [0u8; 16];
    let (mut pos, mut index) = (0, 0);
    while index < 16 && pos < s.len() {
        if s[pos] == b'-' {
            pos += 1;
            continue;
        }
        let pair = s.get(pos..pos + 2)?;
        let hi = (pair[0] as char).to_digit(16)?;
        let lo = (pair[1] as char).to_digit(16)?;
        ret[index] = (hi * 16 + lo) as u8;
        pos += 2;
        index += 1;
    }
    (index == 16 && pos == s.len()).then_some(ret)
}

/// Returns V as the C++ tools print a double, with C's printf %g: six
/// significant digits, trailing zeros dropped, and an exponent for a magnitude
/// below 1e-4 or from 1e6 up.
pub fn double(v: f64) -> String {
    if !v.is_finite() {
        return format!("{v}");
    }
    // the exponent of V rounded to six digits picks the form, as in C
    let sci = format!("{v:.5e}");
    let (mant, exp) = sci.split_once('e').unwrap_or((&sci, "0"));
    let exp: i32 = exp.parse().unwrap_or(0);
    if (-4..6).contains(&exp) {
        trim_fraction(&format!("{v:.*}", (5 - exp) as usize)).to_string()
    } else {
        let sign = if exp < 0 { '-' } else { '+' };
        format!("{}e{sign}{:02}", trim_fraction(mant), exp.abs())
    }
}

/// Returns S, a decimal number, without the trailing zeros of its fraction, and
/// without its point when no fraction is left.
fn trim_fraction(s: &str) -> &str {
    if s.contains('.') {
        s.trim_end_matches('0').trim_end_matches('.')
    } else {
        s
    }
}

/// The broken-down time that localtime_r fills: the struct tm of glibc and of
/// the BSDs, whose first nine fields are the C standard's.
#[repr(C)]
struct Tm {
    tm_sec: c_int,
    tm_min: c_int,
    tm_hour: c_int,
    tm_mday: c_int,
    tm_mon: c_int,
    tm_year: c_int,
    tm_wday: c_int,
    tm_yday: c_int,
    tm_isdst: c_int,
    tm_gmtoff: c_long,
    tm_zone: *const c_char,
}

unsafe extern "C" {
    fn localtime_r(t: *const c_long, tm: *mut Tm) -> *mut Tm;
}

/// Returns the local broken-down time of SECS, seconds since the epoch.
fn local_tm(secs: c_long) -> Tm {
    let mut tm = Tm {
        tm_sec: 0,
        tm_min: 0,
        tm_hour: 0,
        tm_mday: 0,
        tm_mon: 0,
        tm_year: 0,
        tm_wday: 0,
        tm_yday: 0,
        tm_isdst: 0,
        tm_gmtoff: 0,
        tm_zone: std::ptr::null(),
    };
    // SAFETY: localtime_r reads SECS and fills TM, and both outlive the call
    unsafe { localtime_r(&secs, &mut tm) };
    tm
}

/// Returns T as the C++ tools print an algo.UnTime: the local date and time to
/// the second, ISO 8601, then a dot and the nanoseconds with their trailing
/// zeros dropped, when there are any, then the zone's offset, as in -05:00, so
/// the text names T on every host.  The epoch, the zero algo.UnTime, is the
/// unset value and prints as the empty string.  The local time comes from the C
/// library, as std holds no time zone.
pub fn untime(t: SystemTime) -> String {
    let since = t.duration_since(UNIX_EPOCH).unwrap_or_default();
    let mut ret = String::new();
    if !since.is_zero() {
        let secs = since.as_secs() as c_long;
        let tm = local_tm(secs);
        ret = format!(
            "{:04}-{:02}-{:02}T{:02}:{:02}:{:02}",
            tm.tm_year + 1900,
            tm.tm_mon + 1,
            tm.tm_mday,
            tm.tm_hour,
            tm.tm_min,
            tm.tm_sec
        );
        let ns = since.subsec_nanos();
        if ns != 0 {
            ret += ".";
            ret += format!("{ns:09}").trim_end_matches('0');
        }
        let off = tm.tm_gmtoff;
        let mag = off.abs();
        ret += &format!(
            "{}{:02}:{:02}",
            if off < 0 { '-' } else { '+' },
            mag / 3600,
            mag % 3600 / 60
        );
    }
    ret
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::Duration;

    /// Read tuples with quoted values, a repeated name, a value alone, a
    /// comment, an unterminated quote, C escapes and a bad escape, and check
    /// each against what algo::Tuple_ReadStrptr reads.
    #[test]
    fn tuple_reads_as_cpp() {
        let t =
            Tuple::read("open  wname:w-1  gen:3  istream:/a  istream:'/b c'  text:\"x \\\"y\\\"\"");
        assert_eq!(t.head, "open");
        assert_eq!(t.get("wname"), "w-1");
        assert_eq!(t.get("istream"), "/a");
        assert_eq!(t.attrs[3], ("istream".to_string(), "/b c".to_string()));
        assert_eq!(t.get("text"), "x \"y\"");
        assert_eq!(t.get("none"), "");
        let t = Tuple::read("  x2bench-1-2 hello  more:Y # a comment:Z");
        assert_eq!(t.head, "x2bench-1-2");
        assert_eq!(
            t.attrs,
            vec![
                (String::new(), "hello".to_string()),
                ("more".to_string(), "Y".to_string())
            ]
        );
        assert_eq!(Tuple::read("a  b:\"open").get("b"), "open");
        assert_eq!(Tuple::read(""), Tuple::default());
        let t = Tuple::read("a  b:\"\\x41\\101\\a\\v\\q\"  c:2");
        assert_eq!(t.get("b"), "AA\u{7}\u{b}q");
        assert_eq!(t.get("c"), "2");
        assert_eq!(Tuple::read("a  b:\"x\\xg\"  c:2").get("c"), "");
    }

    /// Print values, and check each against what the C++ code prints: an ssim
    /// value bare or quoted, a double as printf %g does, and a local time with
    /// its nanoseconds and without them.
    #[test]
    fn values_print_as_cpp() {
        let vals = [
            ("partclose", "partclose"),
            ("Message too large", r#""Message too large""#),
            ("", r#""""#),
            ("/public/w-%", "/public/w-%"),
            ("user:+rw", "user:+rw"),
            ("-dash", "-dash"),
            ("a\nb", r#""a\nb""#),
            ("tab\there", r#""tab\there""#),
            ("cr\r", r#""cr\r""#),
            ("bell\u{7}", r#""bell\007""#),
            ("\u{1}", r#""\001""#),
            ("\u{fffd}", "\"\u{fffd}\""),
            ("del\u{7f}", r#""del\177""#),
            ("\u{1b}[0m", r#""\033[0m""#),
            ("q\"uote", r#"'q"uote'"#),
            ("it's", r#""it's""#),
            ("both'\"", r#""both'\"""#),
            ("a\"b'c'd", r#""a\"b'c'd""#),
            ("x\"y\"z'", r#"'x"y"z\''"#),
            ("back\\slash", r#""back\\slash""#),
            ("sp ace", r#""sp ace""#),
            ("café", "\"café\""),
            ("a\u{a0}b", "\"a\u{a0}b\""),
        ];
        for (val, want) in vals {
            assert_eq!(ssim_val(val), want, "{val:?}");
        }
        assert_eq!(keyval("gw", "a b"), "  gw:\"a b\"");
        let doubles = [
            (0.0, "0"),
            (6.7e-07, "6.7e-07"),
            (1234.5678, "1234.57"),
            (123456.0, "123456"),
            (1234567.0, "1.23457e+06"),
            (0.0001, "0.0001"),
            (1.234e-05, "1.234e-05"),
            (100.0, "100"),
            (2.5, "2.5"),
            (1e21, "1e+21"),
            (9.9999996, "10"),
        ];
        for (v, want) in doubles {
            assert_eq!(double(v), want, "double({v})");
        }
        let t = UNIX_EPOCH + Duration::new(1_792_940_867, 618_956_280);
        let text = untime(t);
        let zone = &text["2026-10-25T17:07:47.61895628".len()..];
        assert_eq!(&text[16..28], ":47.61895628", "{text}");
        assert_eq!(zone.len(), "-04:00".len(), "{text}");
        assert!(zone.starts_with('-') || zone.starts_with('+'), "{text}");
        let whole = untime(UNIX_EPOCH + Duration::from_secs(1_792_940_867));
        assert_eq!(whole, format!("{}{zone}", &text[..19]), "{whole}");
        assert_eq!(untime(UNIX_EPOCH), "");
    }
}
