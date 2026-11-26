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
# Source: py/test/pyx2_close.py
#

"""Read and write one stream on one pyx2 Connector, let root close the stream
under the writer, and print what the Writer and the Reader each do after.  The
gateway closes a writer three ways that leave its reads open: it revokes the
write permission, deletes the stream, or closes the stream's partition.  lib_x2cli
ends only the write role on each, so the Writer fails and the Reader reads on.
The comptest pyx2.Close runs it against streams r, d and p under /public/pyx2c.

Usage: pyx2_close.py <gw> <token> <bindir>, with the directory holding pyx2.so
on PYTHONPATH."""

import subprocess
import sys

import pyx2


def root(bindir, gw, cmd):
    """Run the x2cli command CMD as root through gateway GW, and fail when it fails."""
    subprocess.run([bindir + '/x2cli', '-gw:' + gw, '-r'], input=cmd + '\n', text=True,
                   stdout=subprocess.DEVNULL, check=True)


def root_write(bindir, gw, path, text):
    """Publish TEXT as one record on PATH with a root x2write."""
    subprocess.run([bindir + '/x2write', '-gw:' + gw, '-r', '-q', '-printacks:N', '-stream:' + path],
                   input=text + '\n', text=True, check=True)


def wait_fail(c, w):
    """Run the library until Writer W fails, and print the failure."""
    for _ in range(300):
        try:
            w.flush(0.1)
        except pyx2.Timeout:
            pass  # a sync the closing stream leaves unanswered; the close comes next
        except pyx2.Error as e:
            print('writer: Error: %s' % e)
            return
        c.poll(0.1)
    print('writer: open after 30 s')


def next_rec(r, timeout=30):
    """Print the next record of Reader R, or how the read ended, waiting up to TIMEOUT seconds."""
    try:
        batch = r.next_batch(timeout)
        if batch is None:
            print('reader: ended')
        else:
            print('reader:', [(rec.seq, rec.data) for rec in batch])
    except pyx2.Timeout as e:
        print('reader: Timeout: %s' % e)
    except pyx2.Error as e:
        print('reader: Error: %s' % e)


def part(c, bindir, gw, name, close, reopen):
    """Read and write stream NAME on Connector C, run CLOSE as root, and check that
    the Writer fails.  Then run REOPEN as root, when given, publish b1 as root and
    print the Reader's next record.  With no REOPEN the stream is gone, and the
    Reader times out on a read that stays open."""
    path = '/public/pyx2c/' + name
    print('part', name)
    r = c.read(path + '@0..')
    w = c.write(path, mode='append')
    w.publish('a0')
    w.flush(30)
    next_rec(r)
    root(bindir, gw, close)
    wait_fail(c, w)
    if reopen:
        root(bindir, gw, reopen)
    if reopen is not None:
        root_write(bindir, gw, path, 'b1')
        next_rec(r)
    else:
        next_rec(r, 1)
    r.close()
    w.close()


def main():
    gw, token, bindir = sys.argv[1:4]
    c = pyx2.Connector(gw=gw, token=token)
    print('connected', c.wait_connected(30))
    part(c, bindir, gw, 'r', 'acl /public/pyx2c/r -addperm:pyx2c:-w', '')
    part(c, bindir, gw, 'p', 'part /sys/txn/part-2 -update -target:close', 'part /sys/txn/part-2 -update -target:open')
    part(c, bindir, gw, 'd', 'path /public/pyx2c/d -del', None)
    c.close()


main()
