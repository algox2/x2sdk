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
# Source: py/test/pyx2_ckpt.py
#

"""Run a pyx2 checkpoint reader over /public/ckin, and print what it reads.  The
comptest pyx2.Ckpt publishes seven inputs and runs it twice.  The first run
takes a checkpoint after the fourth input and fails on the sixth, as a program
that crashes would.  The second run resumes from that checkpoint: it restores the
state the checkpoint wrote and reads on from the fifth input.  After the seventh
it kills its own connection and publishes three more inputs, so it resumes in
place: it empties its state, restores the checkpoint again and reads on from the
fifth input.  After the tenth it takes a last checkpoint and stops itself with
SIGINT, which takes none.  Outside ckpt_run Python answers SIGINT: the first
run sends one before its run and the second one after it, and each prints the
KeyboardInterrupt it raised.  The state is every input read so far, so a resume
that lost or repeated an input would print a different one.

Each input also emits a row of the keyed view /public/ckview, the second output,
with emit_keyed, and some inputs delete a row with emit_msg.  The comptest reads
the view by its keyed index at the end, so a row that a resume lost, repeated or
emitted out of order would read differently.

Usage: pyx2_ckpt.py <gw> first|second <bindir>, the gateway as
Connector(gw=...) takes it, with the directory holding pyx2.so on PYTHONPATH.
The second run calls x2cli and x2write from BINDIR."""

import os
import signal
import subprocess
import sys

import pyx2

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from gen import x2_gen  # noqa: E402


def keyed_delete(key):
    """The framed x2.KeyedMsg that deletes KEY."""
    flags = x2_gen.KeyedFlags()
    flags.del_ = True
    msg = x2_gen.KeyedMsg(key=key.encode(), flags=flags)
    buf = bytearray(msg.size())
    msg.encode_into(buf)
    return bytes(buf)


class Crash(Exception):
    """What the first run raises from its input callback."""


def main():
    first = sys.argv[2] == 'first'
    gw = sys.argv[1]
    bindir = sys.argv[3]
    c = pyx2.Connector(gw=gw, root=True, backoff=0.5, cut='/cut/pyck', state='/public/ckstate',
                       inputs=['/public/ckin'], outputs=['/public/ckout', '/public/ckview'])
    state = []
    nread = []
    dropped = []

    def ctrl_c(when):
        """Send this process SIGINT outside the run, and print what Python raised."""
        try:
            os.kill(os.getpid(), signal.SIGINT)
            print('ctrl-c %s the run: no KeyboardInterrupt' % when)
        except KeyboardInterrupt:
            print('ctrl-c %s the run: KeyboardInterrupt' % when)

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
            print('first input', rec.stream, rec.seq, rec.part_seq)
            try:
                c.write('/public/ckout')
                print('write from a callback: no error')
            except pyx2.Error as e:
                print('write from a callback:', e)
        nread.append(rec.seq)
        state.append(rec.data.decode())
        c.emit('n=%d' % len(state))
        key = 'k%d' % (len(state) % 3)
        c.emit_keyed(key, rec.data, out=1)
        if len(state) == 9:
            c.emit_msg(keyed_delete(key), out=1)
        if len(state) == 4:
            c.checkpoint()
        if first and len(state) == 6:
            raise Crash('after %d inputs' % len(state))
        if not first and len(state) == 7 and not dropped:
            drop()
        if not first and len(state) == 10:
            c.checkpoint()
            os.kill(os.getpid(), signal.SIGINT)

    def on_snap():
        c.publish_snap(','.join(state))
        print('snapshot after', len(state))

    if first:
        ctrl_c('before')
    try:
        c.ckpt_run(on_input, on_snap, on_state, on_reset)
        print('stopped', state)
    except Crash as e:
        print('crashed', e)
    if not first:
        ctrl_c('after')
    c.close()


main()
