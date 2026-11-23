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
# Target: pylib_x2prot (custom) -- The Python port of lib_x2prot: schema ids, openacr layouts, stream addresses and key parts
# Source: py/test/test_lib_x2prot.py
#

"""How the Python tools read a stream address, against what lib_x2prot does in
C++.  The tests replay, case for case, the C++ unit tests
unittest_lib_x2prot_KeyAddr, unittest_lib_x2prot_KeyAddrRange and
unittest_lib_x2prot_KeyHistWindow (cpp/atf_unit/lib_x2prot.cpp), and
unittest_lib_x2cli_MsgrangeParse (cpp/atf_unit/lib_x2cli.cpp).  A key that
holds a 0xff byte in C++ holds U+10FFFF here, since the port holds a key as its
UTF-8 text."""

import unittest

from gen import x2_gen

from lib_x2prot import (INT32_MAX, INT32_MIN, INT64_MAX, key_addr_range, key_addr_str, key_follow_q,
                        key_hist_window_maybe, key_prefix_end, key_range_prefix, make_key_addr,
                        msgrange_parse_str, msgrange_resolve, split_key_addr, split_stream_spec)

ABS = x2_gen.Seqexpr_symbol_abs
EOF = x2_gen.Seqexpr_symbol_eof
INF = x2_gen.Seqexpr_symbol_inf
OPEN = x2_gen.Seqexpr_symbol_open


def yn(flag):
    """FLAG as the C++ tests print a bool: Y or N."""
    return 'Y' if flag else 'N'


def key_addr_result(spec):
    """The address SPEC parsed by split_key_addr, printed as the C++ test's
    KeyAddrResult prints it: ok:<bool> name:<path> range:<range> and the key
    part's fields."""
    ok, name, rng, ks = split_key_addr(spec)
    return ('ok:%s name:%s range:%s keyed:%s index:%s beg:%s prefix:%s end:%s range:%s'
            % (yn(ok), name, rng, yn(ks.keyed), ks.index, ks.beg, yn(ks.prefix), ks.end, yn(ks.range)))


class TestKeyAddr(unittest.TestCase):

    def split(self, spec):
        """Split SPEC with split_key_addr, check that it is well formed, and
        return (name, rng, keyspec)."""
        ok, name, rng, ks = split_key_addr(spec)
        self.assertTrue(ok, spec)
        return name, rng, ks

    def test_key_addr(self):
        """Split stream addresses with split_key_addr, and print them back with
        key_addr_str:
        1. Split addresses with a key, a prefix, a key range, a declared index,
           a position range ahead of the key part and a history window after it.
        2. Check that a bracket holds one key up to its first `]`, so `..`, `@`
           and `:` inside it belong to the key.
        3. Check that a bracket ending in `%` and an empty bracket are prefixes,
           and that `%` and two hex digits decode to one byte, a zero byte
           included.
        4. Check that an unclosed bracket, junk after the last bracket, a bad
           escape and a prefix around `..` are malformed.
        5. Check that key_addr_str encodes `%`, `]` and control characters,
           closes a prefix with `%`, and writes the prefix of every key as `[]`.
        6. Check that key_follow_q holds for the window `..` and for no
           other."""
        cases = [
            ('/public/kv', 'ok:Y name:/public/kv range: keyed:N index: beg: prefix:N end: range:N'),
            ('/public/kv@5..9', 'ok:Y name:/public/kv range:5..9 keyed:N index: beg: prefix:N end: range:N'),
            ('/public/kv[orders:1]', 'ok:Y name:/public/kv range: keyed:Y index: beg:orders:1 prefix:N end: range:N'),
            ('/public/kv[]', 'ok:Y name:/public/kv range: keyed:Y index: beg: prefix:Y end: range:N'),
            ('/public/kv[a..x]..[b]', 'ok:Y name:/public/kv range: keyed:Y index: beg:a..x prefix:N end:b range:Y'),
            ('/public/kv[a]..', 'ok:Y name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:Y'),
            ('/public/kv[]..[b]', 'ok:Y name:/public/kv range: keyed:Y index: beg: prefix:N end:b range:Y'),
            ('/fraud/tx:card[5]..[9]', 'ok:Y name:/fraud/tx range: keyed:Y index:card beg:5 prefix:N end:9 range:Y'),
            ('/sys/cmd[x2db.acl:/cut@all]',
             'ok:Y name:/sys/cmd range: keyed:Y index: beg:x2db.acl:/cut@all prefix:N end: range:N'),
            ('/sys/cmd@..eof[x2db.path:]',
             'ok:Y name:/sys/cmd range:..eof keyed:Y index: beg:x2db.path: prefix:N end: range:N'),
            ('/public/kv[a', 'ok:N name:/public/kv range: keyed:N index: beg: prefix:N end: range:N'),
            ('/public/kv[a]x', 'ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N'),
            ('/public/kv[a]..[b]x', 'ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:Y'),
            ('/fraud/tx:card', 'ok:N name:/fraud/tx range: keyed:N index:card beg: prefix:N end: range:N'),
            ('/sys/cmd[x2db.%]', 'ok:Y name:/sys/cmd range: keyed:Y index: beg:x2db. prefix:Y end: range:N'),
            ('/sys/cmd:kv[x2db.x2node:%]',
             'ok:Y name:/sys/cmd range: keyed:Y index:kv beg:x2db.x2node: prefix:Y end: range:N'),
            ('/public/kv[%]', 'ok:Y name:/public/kv range: keyed:Y index: beg: prefix:Y end: range:N'),
            ('/public/kv[a%25b]', 'ok:Y name:/public/kv range: keyed:Y index: beg:a%b prefix:N end: range:N'),
            ('/public/kv[a%5Db]', 'ok:Y name:/public/kv range: keyed:Y index: beg:a]b prefix:N end: range:N'),
            ('/public/kv[a%5db%]', 'ok:Y name:/public/kv range: keyed:Y index: beg:a]b prefix:Y end: range:N'),
            ('/public/kv[a%5]', 'ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N'),
            ('/public/kv[a%zz]', 'ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N'),
            ('/public/kv[a%]..[b]', 'ok:N name:/public/kv range: keyed:Y index: beg:a prefix:Y end: range:Y'),
            ('/public/kv[a]..[b%]', 'ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end:b range:Y'),
        ]
        for spec, want in cases:
            self.assertEqual(key_addr_result(spec), want, spec)
        name, _, ks = self.split('/fraud/tx:card[5]..[9]')
        self.assertEqual(key_addr_str(name, ks), '/fraud/tx:card[5]..[9]')
        # an @ after one key names positions of that key's history
        name, _, ks = self.split('/public/kv[a@b]@-10..')
        self.assertEqual((ks.hist, ks.histrange, ks.beg), (True, '-10..', 'a@b'))
        self.assertEqual(key_addr_str(name, ks), '/public/kv[a@b]@-10..')
        # and after an id of a named index, positions of that id's records
        name, _, ks = self.split('/public/users:all[5]@-3..')
        self.assertEqual((ks.hist, ks.index, ks.beg, ks.histrange), (True, 'all', '5', '-3..'))
        self.assertEqual(key_addr_str(name, ks), '/public/users:all[5]@-3..')
        self.assertEqual(key_addr_result('/public/users:all[5]..[9]@-3..'),
                         'ok:N name:/public/users range: keyed:Y index:all beg:5 prefix:N end: range:Y')
        # a prefix takes a history window too, and prints back with its %
        name, _, ks = self.split('/sys/cmd[x2db.x2node:%]@-1..')
        self.assertEqual((ks.hist, ks.prefix), (True, True))
        self.assertEqual(key_addr_str(name, ks), '/sys/cmd[x2db.x2node:%]@-1..')
        name, _, ks = self.split('/public/kv[%]')
        self.assertEqual(key_addr_str(name, ks), '/public/kv[]')
        name, _, ks = self.split('/public/kv[a%25b%5D]..[c%5d]')
        self.assertEqual(key_addr_str(name, ks), '/public/kv[a%25b%5D]..[c%5D]')
        ks = x2_gen.Keyspec(keyed=True, beg='a\x01b')
        self.assertEqual(key_addr_str('/public/kv', ks), '/public/kv[a%01b]')
        # a binary key, zero bytes included, decodes whole and prints back
        _, _, ks = self.split('/public/kv[%00%01%00%0Eg%00]')
        self.assertEqual(ks.beg, '\x00\x01\x00\x0eg\x00')
        self.assertEqual(key_addr_str('/public/kv', ks), '/public/kv[%00%01%00%0Eg%00]')
        # the window .. follows; every other window, and none, reads once
        follows = [('/sys/cmd[x2db.x2node:%]@..', True), ('/public/kv[a]@..', True),
                   ('/public/kv[a]@-1..', False), ('/public/kv[a]@..eof', False),
                   ('/public/kv[a]@', False), ('/public/kv[a]', False)]
        for spec, want in follows:
            self.assertEqual(key_follow_q(self.split(spec)[2]), want, spec)

    def test_key_is_utf8(self):
        """Split addresses whose keys hold characters past ASCII, and check the
        UTF-8 rule of the port:
        1. Check that escapes of the two bytes of a character decode to that
           character, and that it prints back as itself.
        2. Check that an escape of a byte that is no part of a UTF-8 character
           decodes to U+FFFD.
        3. Check that a byte of the command line that is no part of a character,
           which Python holds as a surrogate escape, decodes to U+FFFD.
        4. Check that make_key_addr encodes the key, closes a prefix and adds
           `@..` to follow.
        5. Check that split_stream_spec splits at the first `@`."""
        _, _, ks = self.split('/public/kv[%C3%A9té]')
        self.assertEqual(ks.beg, 'été')
        self.assertEqual(key_addr_str('/public/kv', ks), '/public/kv[été]')
        self.assertEqual(self.split('/public/kv[a%FF]')[2].beg, 'a�')
        self.assertEqual(self.split('/public/kv[a\udcff]')[2].beg, 'a�')
        self.assertEqual(make_key_addr('/sys/cmd', 'x2db.x2node:', True, True), '/sys/cmd[x2db.x2node:%]@..')
        self.assertEqual(make_key_addr('/public/kv', 'a]b', False, False), '/public/kv[a%5Db]')
        self.assertEqual(split_stream_spec('/public/kv@5..9@x'), ('/public/kv', '5..9@x'))
        self.assertEqual(split_stream_spec('/public/kv'), ('/public/kv', ''))


def key_addr_range_result(spec):
    """The key range a reader asks for at the address SPEC, printed as the C++
    test's KeyAddrRangeResult prints it: beg:<key> end:<key> range:<bool>, with
    a zero character in the end key shown as \\0.  Return None for a malformed
    SPEC."""
    ok, _, _, ks = split_key_addr(spec)
    key_addr_range(ks)
    end = ks.end.replace('\x00', '\\0')
    return 'beg:%s end:%s range:%s' % (ks.beg, end, yn(ks.range)) if ok else None


class TestKeyAddrRange(unittest.TestCase):

    def test_key_addr_range(self):
        """Turn key addresses into the key ranges a reader asks for, and check
        that:
        1. One key is a range whose two ends are that key, for a declared
           index's id as for a key string, since only the committer knows which
           rule the index reads it by.
        2. A prefix is the range from the prefix to the first key past it, and
           the empty prefix the open range of every key.
        3. A key's history, an id's or a prefix's included, stays a history
           read.
        4. key_prefix_end drops trailing U+10FFFF, and a prefix of U+10FFFF
           alone has an open end.
        5. key_range_prefix gives back the prefix of a prefix read's range, the
           common prefix of a range inside one prefix, and the empty prefix for
           a range whose keys share none or whose end is open."""
        cases = [('/fraud/tx:card[5]', 'beg:5 end:5 range:Y'), ('/fraud/tx:card[]', 'beg: end: range:Y'),
                 ('/fraud/tx:card[5]..[9]', 'beg:5 end:9 range:Y'), ('/public/kv[]', 'beg: end: range:Y'),
                 ('/public/kv[a]', 'beg:a end:a range:Y'), ('/public/kv[a]..[m]', 'beg:a end:m range:Y'),
                 ('/public/kv[a]@-2..', 'beg:a end: range:N'), ('/fraud/tx:card[5]@-2..', 'beg:5 end: range:N'),
                 ('/public/kv[ab%]', 'beg:ab end:ac range:Y'), ('/public/kv[%]', 'beg: end: range:Y'),
                 ('/public/kv[ab%]@-1..', 'beg:ab end: range:N')]
        for spec, want in cases:
            self.assertEqual(key_addr_range_result(spec), want, spec)
        self.assertEqual(key_prefix_end('a\U0010ffff\U0010ffff'), 'b')
        self.assertEqual(key_prefix_end('\U0010ffff'), '')
        self.assertEqual(key_prefix_end(''), '')
        self.assertEqual(key_range_prefix('user/', 'user0'), 'user/')
        self.assertEqual(key_range_prefix('x2db.token:', key_prefix_end('x2db.token:')), 'x2db.token:')
        self.assertEqual(key_range_prefix('user/1', 'user/5'), 'user/')
        self.assertEqual(key_range_prefix('ab\U0010ffff', 'ac'), 'ab\U0010ffff')
        self.assertEqual(key_range_prefix('a', 'm'), '')
        self.assertEqual(key_range_prefix('user/', ''), '')
        self.assertEqual(key_range_prefix('', ''), '')
        # the code point past U+D7FF is U+E000, past the surrogates
        self.assertEqual(key_prefix_end('a퟿'), 'a')


class TestKeyHistWindow(unittest.TestCase):

    def test_key_hist_window(self):
        """Place every window of a key's history that a reader can place as the
        newest LASTN entries, or the whole history, from START on and before
        END, and check each against the C++ cases.  Check that a window whose
        end only the history's own eof could place is refused, and so is one
        that names nothing.  Check that the newest 2147483648 entries read, that
        a refused window leaves LASTN 0, that one position past the i64 range
        holds its START and END at INT64_MAX, and that a number with a
        character after it is refused."""
        cases = [('', (True, 0, 0, 0)), ('3', (True, 0, 3, 4)), ('1..3', (True, 0, 1, 3)),
                 ('2..', (True, 0, 2, 0)), ('-10..', (True, 10, 0, 0)), ('eof-1', (True, 1, 0, 0)),
                 ('..3', (True, 0, 0, 3)), ('eof-2147483648..', (True, 2147483648, 0, 0)),
                 ('9223372036854775807+5', (True, 0, INT64_MAX, INT64_MAX))]
        for rng, want in cases:
            self.assertEqual(key_hist_window_maybe(rng), want, rng)
        for rng in ('eof-5..eof-2', 'eof-3', '..0', '2..0', '5..3', 'eof+3..', '3x'):
            self.assertFalse(key_hist_window_maybe(rng)[0], rng)
        self.assertEqual(key_hist_window_maybe('eof-3'), (False, 0, 0, 0))
        self.assertEqual(key_hist_window_maybe('eof+3..'), (False, 0, 0, 0))


class TestMsgrangeParse(unittest.TestCase):
    """The position range parser and resolver, over every form of the
    grammar."""

    def expr(self, e, symbol, base, off):
        """Check that the x2_gen.Seqexpr E is (SYMBOL, BASE, OFF)."""
        self.assertEqual((e.symbol, e.base, e.off), (symbol, base, off))

    def parse(self, text):
        """Parse TEXT, check that it is well formed, and return the
        x2_gen.Msgrange."""
        ok, r = msgrange_parse_str(text)
        self.assertTrue(ok, text)
        return r

    def refuse(self, *texts):
        """Check that each of TEXTS is refused."""
        for text in texts:
            self.assertFalse(msgrange_parse_str(text)[0], text)

    def resolve(self, text, eof, want_beg, want_end, open_beg=0):
        """Check that TEXT resolves to (WANT_BEG, WANT_END) against EOF for an
        open that answered OPEN_BEG.  An ordinary open states no start
        position, so its OPEN_BEG is zero."""
        self.assertEqual(msgrange_resolve(self.parse(text), eof, open_beg), (want_beg, want_end), text)

    def test_msgrange_parse(self):
        """Parse and resolve a position range in every form of its grammar
        (txt/exe/x2read/README.md), and check what each one names, as
        unittest_lib_x2cli_MsgrangeParse does:
        1. Parse every production, and check each endpoint's symbol, base and
           offset.
        2. Check that malformed text is refused: a bare operator, junk, an
           offset on inf, a character after a number, a sign the grammar has no
           place for, a hex form, a space, a base past INT64_MAX and an offset
           past the range of an i32.
        3. Resolve ranges against an eof, and check that a negative position
           clamps to 0 and a sum past the i64 range holds at INT64_MAX.
        4. Resolve against the position a reference open answered, and check
           that it starts a range with no left endpoint of its own."""
        # empty range -> whole stream, [open, eof): the left endpoint is
        # unstated, so the open that matched the stream supplies it
        r = self.parse('')
        self.assertEqual((r.single, r.follow), (False, False))
        self.expr(r.beg, OPEN, 0, 0)
        self.expr(r.end, EOF, 0, 0)
        # single @N
        r = self.parse('10')
        self.assertTrue(r.single)
        self.expr(r.beg, ABS, 10, 0)
        # single @-5 -> eof-5
        r = self.parse('-5')
        self.assertTrue(r.single)
        self.expr(r.beg, EOF, 0, -5)
        # single @eof
        r = self.parse('eof')
        self.assertTrue(r.single)
        self.expr(r.beg, EOF, 0, 0)
        # single @eof+10
        self.expr(self.parse('eof+10').beg, EOF, 0, 10)
        # single @100-5 (abs 100 - 5 = 95 single)
        self.expr(self.parse('100-5').beg, ABS, 100, -5)
        # A..B
        r = self.parse('10..20')
        self.assertEqual((r.single, r.follow), (False, False))
        self.expr(r.beg, ABS, 10, 0)
        self.expr(r.end, ABS, 20, 0)
        # A.. -> follow
        r = self.parse('100..')
        self.assertTrue(r.follow)
        self.expr(r.beg, ABS, 100, 0)
        self.expr(r.end, INF, 0, 0)
        # A..inf, a synonym for A..
        self.assertTrue(self.parse('100..inf').follow)
        # ..B -- left endpoint unstated
        r = self.parse('..20')
        self.assertFalse(r.follow)
        self.expr(r.beg, OPEN, 0, 0)
        self.expr(r.end, ABS, 20, 0)
        # .. -> [open, inf) follow
        r = self.parse('..')
        self.assertTrue(r.follow)
        self.expr(r.beg, OPEN, 0, 0)
        # eof..
        r = self.parse('eof..')
        self.assertTrue(r.follow)
        self.expr(r.beg, EOF, 0, 0)
        # -20..-10
        r = self.parse('-20..-10')
        self.expr(r.beg, EOF, 0, -20)
        self.expr(r.end, EOF, 0, -10)
        # 10..eof+10 (mixed)
        r = self.parse('10..eof+10')
        self.expr(r.beg, ABS, 10, 0)
        self.expr(r.end, EOF, 0, 10)
        # a bare @, an offset after inf, junk, and an operator with no digits
        # after it
        self.refuse('@', 'inf+1', 'abc', '10..abc', '0-', '0+', 'eof-', '0-..10')
        # a number is decimal digits alone
        self.refuse('1x', '1..2..3', 'eof+10-5', '-', '..-', '--5', '+5', 'eof++5', '0x10', ' 5', '5 ')
        # a base reaches INT64_MAX, and an offset the range of an i32
        self.expr(self.parse('9223372036854775807').beg, ABS, INT64_MAX, 0)
        self.refuse('9223372036854775808', '99999999999999999999')
        self.expr(self.parse('eof-2147483648').beg, EOF, 0, INT32_MIN)
        self.expr(self.parse('-2147483648').beg, EOF, 0, INT32_MIN)
        self.refuse('-2147483649')
        self.expr(self.parse('eof+2147483647').beg, EOF, 0, INT32_MAX)
        self.refuse('eof+2147483648', 'eof-4294967297')
        # resolve against an ordinary open
        self.resolve('', 100, 0, 100)
        self.resolve('0..10', 100, 0, 10)
        self.resolve('eof', 100, 100, 101)
        self.resolve('-10', 100, 90, 91)
        self.resolve('-10..eof', 100, 90, 100)
        self.resolve('-20..-10', 100, 80, 90)
        self.resolve('10..eof+10', 100, 10, 110)
        self.resolve('100..', 50, 100, INT64_MAX)
        self.resolve('100..inf', 50, 100, INT64_MAX)
        self.resolve('..50', 100, 0, 50)
        # negative clamping: -100 with eof=5 -> -95 clamped to 0
        self.resolve('-100', 5, 0, 1)
        # a sum past the i64 range holds at INT64_MAX
        self.resolve('inf', 100, INT64_MAX, INT64_MAX)
        self.resolve('9223372036854775807', 100, INT64_MAX, INT64_MAX)
        self.resolve('9223372036854775807+5', 100, INT64_MAX, INT64_MAX)
        self.resolve('eof+2147483647', INT64_MAX - 1, INT64_MAX, INT64_MAX)
        # A reference open answers a position per stream, and that position is
        # where a range with no left endpoint of its own begins -- which is how
        # `x2read /cut/x/cut^` resumes at the checkpoint instead of at zero.
        self.resolve('', 100, 40, 100, open_beg=40)
        self.resolve('..', 100, 40, INT64_MAX, open_beg=40)
        self.resolve('..90', 100, 40, 90, open_beg=40)
        # A stated left endpoint is the reader's own decision and wins over the
        # position the open offered, in either direction.
        self.resolve('10..', 100, 10, INT64_MAX, open_beg=40)
        self.resolve('60..', 100, 60, INT64_MAX, open_beg=40)
        self.resolve('eof..', 100, 100, INT64_MAX, open_beg=40)
        self.resolve('50', 100, 50, 51, open_beg=40)

    def test_reader_ranges(self):
        """Resolve every position range form the x2read README defines against
        an open that answered start 0 and eof 30, and check the positions each
        comes back as.  Resolve the forms that leave the left endpoint out
        against an open that answered start 3.  Check that inf resolves to
        INT64_MAX, and that each form off the grammar is refused, a number with
        a character after its digits and a second `..` among them."""
        cases = [('7', 0, 7, 8), ('0..2', 0, 0, 2), ('..5', 0, 0, 5), ('1..eof', 0, 1, 30),
                 ('..eof', 0, 0, 30), ('..', 0, 0, INT64_MAX), ('3..', 0, 3, INT64_MAX),
                 ('3..inf', 0, 3, INT64_MAX), ('eof..', 0, 30, INT64_MAX), ('eof..eof+4', 0, 30, 34),
                 ('-5..eof', 0, 25, 30), ('-20..-10', 0, 10, 20), ('1..eof+3', 0, 1, 33),
                 ('eof-1', 0, 29, 30), ('5+2..eof-2', 0, 7, 28), ('-50..eof', 0, 0, 30),
                 ('..5', 3, 3, 5), ('..', 3, 3, INT64_MAX), ('inf..5', 0, INT64_MAX, 5)]
        for text, start, beg, end in cases:
            self.resolve(text, 30, beg, end, open_beg=start)
        self.refuse('x..y', 'inf+3', '5..eof+', 'eof+x', 'eof+10-5', '1..2..3', '10x')


if __name__ == '__main__':
    unittest.main()
