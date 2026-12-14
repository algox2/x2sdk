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
# Source: py/pyx2read.py
#

"""Read a range of a stream with pyx2 and print one record per line: the data of
an x2.RawMsg, or the raw bytes of any other payload, or with -time its event time.  Run as a native-api
userproc, it reads over the shm pair named by the -proc argument that x2sup
appends.  pyx2.so comes from PYTHONPATH, or else from the tree's lib/."""

import argparse
import os
import sys

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'lib'))
import pyx2  # noqa: E402


def main():
    """Parse the command line, print the range, and return the exit code."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-gw', '--gw', default='', help='gateway x2 port, host:port')
    parser.add_argument('-stream', '--stream', default='/public/anon', help='stream to read')
    parser.add_argument('-beg', '--beg', type=int, default=0,
                        help='first position to read, in a follow as well')
    parser.add_argument('-end', '--end', type=int, default=0, help='position to stop before; 0 reads to the eof at open')
    parser.add_argument('-token', '--token', default='', help='bearer token; none reads as anon')
    parser.add_argument('-follow', '--follow', action='store_true',
                        help="follow the stream's tail instead of reading a range of it")
    parser.add_argument('-nrec', '--nrec', type=int, default=0,
                        help='stop after this many records; 0 leaves a follow unbounded')
    parser.add_argument('-time', '--time', action='store_true',
                        help="print each record's event time, in nanoseconds since the epoch, in place of its data")
    parser.add_argument('-proc', '--proc', default='', help=argparse.SUPPRESS)
    # x2sup appends -proc:<spec>, which argparse reads as -proc=<spec>
    args = parser.parse_args(['-proc=' + a[len('-proc:'):] if a.startswith('-proc:') else a
                              for a in sys.argv[1:]])
    end = '' if args.follow else str(args.end) if args.end else 'eof'
    ret = 0
    out = sys.stdout.buffer
    try:
        c = pyx2.Connector(gw=args.gw, token=args.token, proc=args.proc)
        seen = 0
        for rec in c.read('%s@%d..%s' % (args.stream, args.beg, end)):
            out.write(b'%d' % rec.event_time if args.time else rec.data)
            out.write(b'\n')
            seen += 1
            if args.nrec and seen >= args.nrec:
                break
        c.close()
    except pyx2.Error as e:
        print('pyx2read:', e, file=sys.stderr)
        ret = 1
    out.flush()
    return ret


if __name__ == '__main__':
    sys.exit(main())
