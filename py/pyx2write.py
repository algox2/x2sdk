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
# Source: py/pyx2write.py
#

"""Publish each line of standard input as one record on a stream with pyx2, and
exit once the cluster has every record.  An empty line is skipped.  The stream is
opened in append mode, so the gateway drops a record published twice.  Run as a
native-api userproc, it writes over the shm pair named by the -proc argument that
x2sup appends.  pyx2.so comes from PYTHONPATH, or else from the tree's lib/."""

import argparse
import os
import sys

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'lib'))
import pyx2  # noqa: E402


def main():
    """Parse the command line, write stdin to the stream, and return the exit code."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-gw', '--gw', default='', help='gateway x2 port, host:port')
    parser.add_argument('-stream', '--stream', default='/public/anon', help='stream to write')
    parser.add_argument('-token', '--token', default='', help='bearer token; none writes as anon')
    parser.add_argument('-proc', '--proc', default='', help=argparse.SUPPRESS)
    # x2sup appends -proc:<spec>, which argparse reads as -proc=<spec>
    args = parser.parse_args(['-proc=' + a[len('-proc:'):] if a.startswith('-proc:') else a
                              for a in sys.argv[1:]])
    ret = 0
    try:
        c = pyx2.Connector(gw=args.gw, token=args.token, proc=args.proc)
        w = c.write(args.stream, mode='append')
        for line in sys.stdin.buffer:
            line = line.rstrip(b'\n').rstrip(b'\r')
            if line:
                w.publish(line)
        w.flush()
        c.close()
    except pyx2.Error as e:
        print('pyx2write:', e, file=sys.stderr)
        ret = 1
    return ret


if __name__ == '__main__':
    sys.exit(main())
