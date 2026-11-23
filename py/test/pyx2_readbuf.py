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
# Source: py/test/pyx2_readbuf.py
#

"""Drive pyx2's bound on the records its reads hold untaken (readbuf), and print
what each call answers.  The comptest pyx2.Smoke runs it after pyx2_check.py, in a
process of its own, since a process holds one Connector.

Usage: pyx2_readbuf.py <gw>, the gateway as Connector(gw=...) takes it, with the
directory holding pyx2.so on PYTHONPATH."""

import re
import sys

import pyx2


def main():
    # a batch indexes its records by u32 offset, so a readbuf above 2 GiB is refused
    try:
        pyx2.Connector(gw=sys.argv[1], root=True, readbuf=3 << 30)
        print('readbuf 3 GiB: no error')
    except pyx2.Error as e:
        print('readbuf 3 GiB: Error:', e)
    c = pyx2.Connector(gw=sys.argv[1], root=True, readbuf=2000)
    c.create_stream('/public/hold', 30)
    w = c.write('/public/hold')
    for i in range(50):
        w.publish(b'%-100d' % i)
    print('flush eof', w.flush(30))

    # a read nobody takes fills past readbuf while another read waits, and the
    # waiting read is refused, naming the read that holds the bytes
    held = c.read('/public/hold@0..eof')
    quiet = c.read('/public/anon@eof..')
    try:
        quiet.next_batch(30)
        print('quiet: no error')
    except pyx2.Error as e:
        print('quiet: Error:', re.sub(r'hold \d+ bytes', 'hold N bytes', str(e)))

    # a writer's wait needs input too (pubcredit, the acks), so while the held
    # read is full it is refused the same way, and the held read grows no further
    w.publish(b'%-100d' % 50)
    try:
        print('flush while full: eof', w.flush(5))
    except pyx2.Error as e:
        print('flush while full: Error:', re.sub(r'hold \d+ bytes', 'hold N bytes', str(e)))

    # poll returns at once, since the held records are what there is to take, and
    # a take with timeout 0 waits for nothing, so it is no refusal
    c.poll(30)
    print('poll returned')
    try:
        quiet.next_batch(0)
    except pyx2.Timeout as e:
        print('quiet drain: Timeout:', e)

    # taking the held records frees the bound, and none of them is lost
    seqs = [rec.seq for rec in held]
    print('held', len(seqs), seqs == list(range(50)))
    try:
        quiet.next_batch(0.2)
    except pyx2.Timeout as e:
        print('quiet after take: Timeout:', e)
    c.close()


main()
