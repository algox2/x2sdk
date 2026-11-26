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
# Target: pylib_x2cli (custom) -- The pure-Python client of X2: the x2cli library, its loop, its tools and its tests
# Source: py/test/x2_ckpt.py
#

"""Run a py/x2 checkpoint reader over /public/ckin, and print what it reads.
This is py/test/pyx2_ckpt.py on x2.Ckpt, and the pyckpt step of x2test ckpt.func runs it as
pyx2.Ckpt runs that script, so the two print the same lines.  The first run
takes a checkpoint after the fourth input and fails on the sixth.  The second
run resumes from that checkpoint and reads on from the fifth input.  After the
seventh it kills its own connection and publishes three more inputs, so it
resumes in place from the checkpoint again.  After the tenth it takes a last
checkpoint and stops itself with SIGTERM, which takes none.

Each input also emits a row of the keyed view /public/ckview, the second output,
and the ninth deletes a row, so the view read at the end shows a row that a
resume lost, repeated or emitted out of order.

Usage: x2_ckpt.py <gw> first|second <bindir> <token>, logging in with the
bearer token TOKEN.  The second run calls x2cli and x2write from BINDIR."""

import os
import signal
import subprocess
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import x2  # noqa: E402
from gen import x2_gen  # noqa: E402


def keyed(key, value=b'', delete=False):
    """The framed x2.KeyedMsg that sets KEY to VALUE, or deletes KEY."""
    flags = x2_gen.KeyedFlags()
    flags.del_ = delete
    msg = x2_gen.KeyedMsg(key=key.encode(), flags=flags, payload=b'' if delete else x2.raw(value))
    buf = bytearray(msg.size())
    msg.encode_into(buf)
    return bytes(buf)


def log(tag, attrs):
    """Print the reader's log line TAG with ATTRS as pyx2 prints lib_x2cli's."""
    print('x2.' + tag + ''.join('  %s:%s' % (k, v) for k, v in attrs))


class Crash(Exception):
    """What the first run raises from its input callback."""


def main():
    first = sys.argv[2] == 'first'
    gw = sys.argv[1]
    bindir = sys.argv[3]
    token = sys.argv[4]
    ck = x2.Ckpt('/cut/pyck', '/public/ckstate', ['/public/ckin'],
                 ['/public/ckout', '/public/ckview'], log=log)
    state = []
    nread = []
    dropped = []

    def drop():
        """Kill this reader's connection, then publish the last three inputs, which
        reach the reader only once it resumes."""
        x2cli = [bindir + '/x2cli', '-gw:' + gw, '-r']
        conns = subprocess.run(x2cli, input='conn % -lso -ssim\n', capture_output=True, text=True).stdout
        conn = [w[5:] for line in conns.splitlines() if 'stream:/public/ckout' in line
                for w in line.split() if w.startswith('conn:')]
        subprocess.run(x2cli, input='conn %s -kill\n' % conn[0], capture_output=True, text=True, check=True)
        subprocess.run([bindir + '/x2write', '-gw:' + gw, '-r', '-q', '-stream:/public/ckin'],
                       input='r7\nr8\nr9\n', capture_output=True, text=True, check=True)
        dropped.append(True)
        print('dropped the connection')

    def on_reset():
        state[:] = []
        nread[:] = []
        print('reset')

    def on_state(rec):
        state[:] = rec.data.decode().split(',')
        print('restored', state)

    def on_input(rec):
        if not nread:
            print('first input', ck.stream, rec.seq)
        nread.append(rec.seq)
        state.append(rec.data.decode())
        ck.emit(x2.raw(b'n=%d' % len(state)))
        key = 'k%d' % (len(state) % 3)
        ck.emit(keyed(key, rec.data), out=1)
        if len(state) == 9:
            ck.emit(keyed(key, delete=True), out=1)
        if len(state) == 4:
            ck.checkpoint()
        if first and len(state) == 6:
            raise Crash('after %d inputs' % len(state))
        if not first and len(state) == 7 and not dropped:
            drop()
        if not first and len(state) == 10:
            ck.checkpoint()
            os.kill(os.getpid(), signal.SIGTERM)

    def on_snap():
        ck.publish_snap(x2.raw(','.join(state).encode()))
        print('snapshot after', len(state))

    try:
        ck.run(x2.Options(gw, token=token, conn_backoff=0.5), on_input, on_snap, on_state, on_reset)
        print('stopped', state)
    except Crash as e:
        print('crashed', e)


main()
