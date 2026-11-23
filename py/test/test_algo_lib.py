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
# Source: py/test/test_algo_lib.py
#

"""How the Python tools read ssim and time latencies, against what algo_lib and
lib_ams do in C++."""

import unittest

from algo_lib import Tuple, keyval, ssim_val
from lib_ams import Lathist


class TestTuple(unittest.TestCase):

    def test_tuple_reads_as_cpp(self):
        """Read tuples with quoted values, a repeated name, a value alone, a
        comment, an unterminated quote, C escapes and a bad escape, and check
        each against what algo::Tuple_ReadStrptr reads."""
        t = Tuple.read('open  wname:w-1  gen:3  istream:/a  istream:\'/b c\'  text:"x \\"y\\""')
        self.assertEqual(t.head, 'open')
        self.assertEqual((t.get('wname'), t.get('istream'), t.get('text'), t.get('none')), ('w-1', '/a', 'x "y"', ''))
        self.assertEqual(t.attrs[3], ('istream', '/b c'))
        t = Tuple.read('  x2bench-1-2 hello  more:Y # a comment:Z')
        self.assertEqual((t.head, t.attrs), ('x2bench-1-2', [('', 'hello'), ('more', 'Y')]))
        self.assertEqual(Tuple.read('a  b:"open').get('b'), 'open')
        self.assertEqual((Tuple.read('').head, Tuple.read('').attrs), ('', []))
        t = Tuple.read('a  b:"\\x41\\101\\a\\v\\q"  c:2')
        self.assertEqual((t.get('b'), t.get('c')), ('AA\a\vq', '2'))
        self.assertEqual(Tuple.read('a  b:"x\\xg"  c:2').get('c'), '')
        # an escape is a byte, so two of them make one UTF-8 character
        self.assertEqual(Tuple.read('a  b:"\\xc3\\xa9"').get('b'), '\u00e9')

    def test_values_print_as_cpp(self):
        """Print ssim values, and check each is bare or quoted as the C++ tools
        print it."""
        self.assertEqual([ssim_val(v) for v in ('partclose', 'Message too large', '/public/w-%', '')],
                         ['partclose', '"Message too large"', '/public/w-%', '""'])
        self.assertEqual(keyval('gw', 'a b'), '  gw:"a b"')

    def test_values_quote_as_cpp(self):
        """Print values that need quotes or escapes, and check each against what
        algo::strptr_PrintSsim prints for it, as ssimfilt shows."""
        table = [
            ('partclose', 'partclose'),
            ('', '""'),
            ('/public/w-%', '/public/w-%'),
            ('user:+rw', 'user:+rw'),
            ('-dash', '-dash'),
            ('a\nb', '"a\\nb"'),
            ('tab\there', '"tab\\there"'),
            ('cr\r', '"cr\\r"'),
            ('bell\x07', '"bell\\007"'),
            ('\x01', '"\\001"'),
            ('del\x7f', '"del\\177"'),
            ('\x1b[0m', '"\\033[0m"'),
            ('q"uote', "'q\"uote'"),
            ("it's", '"it\'s"'),
            ('both\'"', '"both\'\\""'),
            ('a"b\'c\'d', '"a\\"b\'c\'d"'),
            ('x"y"z\'', "'x\"y\"z\\''"),
            ('back\\slash', '"back\\\\slash"'),
            ('sp ace', '"sp ace"'),
            ('caf\u00e9', '"caf\u00e9"'),
            ('a\u00a0b', '"a\u00a0b"'),
            ('\ud800', '"\\355\\240\\200"'),
            ('\ufffd', '"\ufffd"'),
        ]
        for value, want in table:
            self.assertEqual(ssim_val(value), want, repr(value))


class TestLathist(unittest.TestCase):

    def test_quantiles_read_as_lib_ams(self):
        """Time 1000 latencies of 100 us and 10 of 1 ms in one window, and check
        the figures lib_ams's buckets and rounding give: 100 us at the median,
        999 us past p99, the exact min, max and average.  Then close an empty
        window and check that the summary stays."""
        lat = Lathist('lat-test')
        lat.record(100_000, 1000)
        lat.record(1_000_000, 10)
        lat.snapshot()
        rep = lat.report()
        self.assertEqual((rep.nmsg, rep.p50_usec, rep.p90_usec, rep.p999_usec), (1010, 100.0, 100.0, 999.0))
        self.assertEqual((rep.min_usec, rep.max_usec), (100.0, 1000.0))
        self.assertAlmostEqual(rep.avg_usec, 108.91, places=2)
        lat.snapshot()
        self.assertEqual(lat.report().p999_usec, 999.0)
        self.assertEqual(lat.n_sample, 0)


if __name__ == '__main__':
    unittest.main()
