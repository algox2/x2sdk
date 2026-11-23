# Copyright (C) 2026 AlgoX2 Corp
#
# License: Apache
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# Target: pyalgo_lib (custom) -- The Python port of the part of algo_lib that the Python tools share
# Source: py/algo_lib.py
#

"""The part of the C++ algo_lib that the Python tools share.  A tool reads a line
of ssim as a Tuple and prints an attribute with keyval, and it prints a double
and an algo.UnTime with double and untime, so every line a Python tool prints
reads as the C++ tool's line does."""

import time

# what the C++ tools print bare in an ssim value
_BARE = set('abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_;&*^%$@.!:,+/-')
# the characters that end a bare value, and a bare name besides the colon
_BREAK_VALUE = set('[]{}()\t \r\n')
_BREAK_NAME = _BREAK_VALUE | {':'}
# the C escapes a quoted value may hold
_ESCAPE = {'a': '\a', 'b': '\b', 'f': '\f', 'n': '\n', 'r': '\r', 't': '\t', 'v': '\v'}


class Tuple:
    """An ssim tuple, as algo::Tuple holds one: the head, which is the value of
    its first word, and the name:value attributes after it, in order.  A name
    may repeat, as the istream attributes of an x2bench open do."""

    def __init__(self, head='', attrs=None):
        self.head = head
        self.attrs = attrs if attrs is not None else []

    @classmethod
    def read(cls, line):
        """Return the tuple that LINE holds, read as algo::Tuple_ReadStrptr
        reads one.  A word is a name and a value joined by a colon, or a value
        alone, and either part may be quoted with " or '.  The first word is the
        head.  Reading stops at a # outside a quote and at a word it can not
        start, and an unterminated quote takes the rest of the line."""
        ret = cls()
        first = True
        i = _skip_ws(line, 0)
        while i < len(line) and line[i] != '#':
            value, end = _read_word(line, i, False)
            name = ''
            if line[end:end + 1] == ':':
                name = value
                value, end = _read_word(line, end + 1, True)
            if end == i:
                break
            if first:
                ret.head = value
            else:
                ret.attrs.append((name, value))
            first = False
            i = _skip_ws(line, end)
        return ret

    def get(self, key):
        """Return the value of the first attribute named KEY, or ''."""
        return next((v for k, v in self.attrs if k == key), '')


def _skip_ws(s, i):
    """Return the index of the first character of S from I on that is not white
    space."""
    while i < len(s) and s[i] in ' \t\r\n':
        i += 1
    return i


def _unescape(s, i):
    """Read the C escape of S whose first character, the one after the
    backslash, is at I, as algo::UnescapeC does, and return the byte it stands
    for, as bytes, with the index after it: \\a \\b \\f \\n \\r \\t \\v, up to three
    octal digits, or x and up to two hex digits.  Any other character stands for
    itself, as UTF-8.  Return None for an x with no hex digit and for a backslash
    at the end of S."""
    def digits(beg, most, alphabet, base):
        j = beg
        while j < len(s) and j < beg + most and s[j] in alphabet:
            j += 1
        return (bytes([int(s[beg:j], base) & 0xff]), j) if j > beg else None
    if i >= len(s):
        return None
    if s[i] in 'xX':
        return digits(i + 1, 2, '0123456789abcdefABCDEF', 16)
    if s[i] in '01234567':
        return digits(i, 3, '01234567', 8)
    return _ESCAPE.get(s[i], s[i]).encode('utf-8'), i + 1


def _read_word(s, i, value):
    """Read one word of S at index I, as algo::cstring_ReadCmdarg does, and
    return it with the index after it.  A quoted word ends at its closing quote,
    and a backslash inside it escapes the next character as in C (_unescape).  A
    raw newline or a bad escape inside a quoted word ends the word and the line.
    A bare word ends at white space or a bracket, and a bare name, which VALUE
    false asks for, also at a colon."""
    ret = bytearray()
    if s[i:i + 1] in ('"', "'"):
        quote = s[i]
        i += 1
        while i < len(s):
            ch = s[i]
            i += 1
            if ch == quote:
                break
            if ch in '\r\n':
                i = len(s)
                break
            if ch == '\\':
                esc = _unescape(s, i)
                if esc is None:
                    i = len(s)
                    break
                b, i = esc
                ret += b
            else:
                ret += ch.encode('utf-8')
        return ret.decode('utf-8', 'replace'), i
    stop = _BREAK_VALUE if value else _BREAK_NAME
    j = i
    while j < len(s) and s[j] not in stop:
        j += 1
    return s[i:j], j


def ssim_val(s):
    """S as an ssim value, printed as algo::strptr_PrintSsim prints it: bare when
    every byte is one the ssim tools print bare, and quoted with C escapes
    otherwise, as an empty S is.  S is text, or bytes printed as they are."""
    if isinstance(s, bytes):
        # latin-1 maps each byte to one character, and none past ASCII prints bare
        b = s
        s = b.decode('latin-1')
    else:
        # surrogatepass gives a lone surrogate the bytes C++ reads as invalid UTF-8
        b = s.encode('utf-8', 'surrogatepass')
    if s != '' and all(c in _BARE for c in s):
        return s
    quote = '"' if s.count("'") - s.count('"') >= 0 else "'"
    out = [quote]
    i = 0
    while i < len(b):
        n = _utf8_seq_len(b, i)
        if n > 0:
            out.append(b[i:i + n].decode('utf-8'))
            i += n
        else:
            out.append(_quoted_char(b[i], quote))
            i += 1
    out.append(quote)
    return ''.join(out)


def _utf8_seq_len(b, i):
    """The length of the valid multi-byte UTF-8 sequence at I of bytes B, and 0
    for an ASCII or invalid byte, as algo::Utf8SeqLen counts it."""
    c = b[i]
    n = 2 if 0xC2 <= c <= 0xDF else 3 if 0xE0 <= c <= 0xEF else 4 if 0xF0 <= c <= 0xF4 else 0
    if n == 0 or len(b) - i < n or any(b[i + j] & 0xC0 != 0x80 for j in range(1, n)):
        n = 0
    elif n == 3 and ((c == 0xE0 and b[i + 1] & 0xE0 == 0x80) or (c == 0xED and b[i + 1] & 0xE0 == 0xA0)):
        n = 0
    elif n == 4 and ((c == 0xF0 and b[i + 1] & 0xF0 == 0x80) or (c == 0xF4 and b[i + 1] & 0xF0 > 0x80)):
        n = 0
    return n


def _quoted_char(c, quote):
    """Byte C inside a value quoted by QUOTE, escaped as algo's _PrintQuotedChar
    escapes it."""
    ch = chr(c)
    if ch == quote or ch == '\\':
        ret = '\\' + ch
    elif ch in _ESC:
        ret = _ESC[ch]
    elif c < 32 or c >= 127:
        ret = '\\%03o' % c
    else:
        ret = ch
    return ret


_ESC = {'\n': '\\n', '\t': '\\t', '\r': '\\r'}


def keyval(key, value):
    """KEY and VALUE as algo::PrintAttrSpace prints an attribute: two spaces,
    the key, a colon, and the value as ssim."""
    return '  %s:%s' % (key, ssim_val(str(value)))


def uuid(value):
    """Return the 16 bytes VALUE as algo::Uuid_Print prints an algo.Uuid:
    lowercase hex in the groups 8-4-4-4-12, joined by dashes."""
    h = bytes(value).hex()
    return '%s-%s-%s-%s-%s' % (h[0:8], h[8:12], h[12:16], h[16:20], h[20:32])


def read_uuid(text):
    """Return the 16 bytes TEXT holds as hex, as algo::Uuid_ReadStrptrMaybe reads
    them: 16 pairs of hex digits, with a dash allowed before any pair, and
    nothing after the last pair.  Return None for any other text."""
    out = bytearray()
    pos = 0
    ok = True
    while ok and len(out) < 16 and pos < len(text):
        if text[pos] == '-':
            pos += 1
            continue
        pair = text[pos:pos + 2]
        ok = len(pair) == 2 and all(c in '0123456789abcdefABCDEF' for c in pair)
        if ok:
            out.append(int(pair, 16))
        pos += 2
    return bytes(out) if ok and len(out) == 16 and pos == len(text) else None


def double(v):
    """V as the C++ tools print a double, which is C's printf %g: six
    significant digits, trailing zeros dropped, and an exponent for a magnitude
    below 1e-4 or from 1e6 up."""
    return '%g' % v


def untime(ns):
    """NS, nanoseconds since the epoch, as the C++ tools print an algo.UnTime:
    the local date and time to the second, ISO 8601, then a dot and the
    nanoseconds with their trailing zeros dropped, when there are any, then the
    zone's offset, as in -05:00, so the text names NS on every host.  The zero
    time is the unset value and prints as the empty string."""
    ret = ''
    if ns:
        sec, frac = divmod(ns, 1000000000)
        local = time.localtime(sec)
        ret = time.strftime('%Y-%m-%dT%H:%M:%S', local)
        if frac:
            ret += '.' + ('%09d' % frac).rstrip('0')
        off = local.tm_gmtoff
        ret += '%s%02d:%02d' % ('-' if off < 0 else '+', abs(off) // 3600, abs(off) % 3600 // 60)
    return ret
