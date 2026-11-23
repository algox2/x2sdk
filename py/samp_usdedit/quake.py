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
# Target: samp_usdedit (custom) -- The samp_usdedit sample: carts and visitors edit one USD warehouse through X2
# Source: py/samp_usdedit/quake.py
#

"""Shake the warehouse of the demo for a while, as the page's earthquake button does.

  quake.py [-force:0.9] [-seconds:6]

The script writes the stream <prefix>/in/quake, embedded in the partition the
composer reads.  It sets /factory/floor.x2:quake to FORCE, the peak acceleration
of the ground in g, waits SECONDS, and deletes the row, which ends the shaking.
env.py shakes the boxes while the row is set.  At 0.9 g for 6 s dozens of boxes fall
off the shelves; at 1.5 g for 8 s about a quarter of them do.
"""

import argparse
import signal
import sys
import time

import compose
import factory
import record

NAME = 'quake'
KEY = record.make_key(factory.FLOOR_PATH + '.' + record.QUAKE, 'default')


def main():
    """Parse the command line, shake the warehouse, and return the exit code."""
    import pyx2
    import writer
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-force', type=float, default=0.9, help='peak acceleration of the ground in g')
    parser.add_argument('-seconds', type=float, default=6.0, help='how long the ground shakes')
    parser.add_argument('-prefix', default='/public/samp_usdedit', help='directory of the writer streams')
    parser.add_argument('-part', default='/sys/txn/part-1', help='the partition the writer streams embed in')
    args = parser.parse_args([compose.x2_flag(a) for a in sys.argv[1:]])
    if not 0 < args.force <= 2 or not 0 < args.seconds <= 60:
        parser.error('-force takes 0 to 2 g and -seconds 0 to 60')
    # as root, as demo.sh's x2cli is, since only root writes under PREFIX
    conn = pyx2.Connector(root=True)
    out = writer.Writer(conn, args.prefix, args.part, NAME, NAME)
    out.edit('layout', KEY, record.value('double', args.force))
    out.flush(10)
    print('quake: %.2f g for %g s' % (args.force, args.seconds), flush=True)
    # a TERM or a HUP, as a timeout or a closed terminal sends, stops the quake as Ctrl-C does
    signal.signal(signal.SIGTERM, signal.default_int_handler)
    signal.signal(signal.SIGHUP, signal.default_int_handler)
    end = time.monotonic() + args.seconds
    try:
        while time.monotonic() < end:
            conn.poll(end - time.monotonic())
    finally:
        out.edit('layout', KEY, None)
        out.flush(10)
        conn.close()
    print('quake: ended', flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
