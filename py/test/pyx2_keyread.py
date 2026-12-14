#!/usr/bin/env python3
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
# Target: pyx2 (so) -- Python extension module: an X2 client built on lib_x2cli
# Exceptions: yes
# Source: py/test/pyx2_keyread.py
#

"""Read each key address on the command line with pyx2, one Reader after
another, and print every record as x2read prints it.  The x2test index_key.func step
pykeyread holds the output to x2read's for the same addresses.

A read of anything but one plain key, name[key], is a row read, and each of
its records prints as the C++ x2read's report.x2read_record line, its text
quoted.

With -extend before the addresses, it calls Reader.extend on each read once the
read ends, and prints the error a key read raises.

Usage: pyx2_keyread.py <gw> [-extend] <address>..., the gateway as
Connector(gw=...) takes it, with the directory holding pyx2.so on PYTHONPATH."""

import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
# the tree's pyx2.so, after any PYTHONPATH that names another build's (py/pyx2read.py does the same)
sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'lib'))

import pyx2
from algo_lib import keyval, ssim_val
from gen import x2_gen
import lib_x2prot
import x2tool


def record_line(rec):
    """REC, a record of a row read, as x2read's report.x2read_record line: its
    position, its stream with the lane taken off, the stream's path, and its
    text quoted."""
    sid = x2_gen.StreamId(rec.stream_id)
    sid.lane = x2_gen.StreamId().lane
    return ('report.x2read_record' + keyval('seq', rec.seq)
            + keyval('stream_id', x2tool.stream_id_text(sid.value))
            + keyval('path', rec.stream or '')
            + '  data:' + ssim_val(rec.text().rstrip()))


def main():
    c = pyx2.Connector(gw=sys.argv[1])
    c.wait_connected(30)
    extend = sys.argv[2:3] == ['-extend']
    for addr in sys.argv[3 if extend else 2:]:
        try:
            r = c.read(addr)
            asrow = not lib_x2prot.plain_key_q(lib_x2prot.split_key_addr(addr)[3])
            for rec in r:
                print(record_line(rec) if asrow else rec.text())
            if extend:
                r.extend(1000)
        except pyx2.Error as e:
            print('pyx2.error', e)


if __name__ == '__main__':
    main()
