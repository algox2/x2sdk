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
# Source: py/samp_usdedit/writer.py
#

"""A writer of the collaborative USD demo on X2: a stream of its own, embedded in the
partition the composer reads, opened in append mode.

The writer numbers its events from the stream's eof, and its count N is the
position each event takes on the stream.  The gateway ignores a position below the
one it expects, so a copy that a resend makes lands once.
"""

import re
import subprocess

import record


def make_streams(prefix, part, names):
    """Make the writer stream PREFIX/in/NAME on the partition PART for each of NAMES
    that the directory lacks, in one run of x2cli after one listing.  A create
    of a stream that exists costs as much as a fresh one, about 4 ms, so a crowd
    of 2,000 that ran before starts in one listing rather than in 8 seconds."""
    listing = subprocess.run(['x2cli', '-r', '-ssim'], input='ls %s/in\n' % prefix, text=True,
                             stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout
    have = {m.group(1).rsplit('/', 1)[-1] for m in re.finditer(r'^x2rest\.Pathname .* path:(\S+)', listing, re.M)}
    missing = [name for name in names if name not in have]
    if missing:
        cmd = 'path %s/in -create -t:dir -p\n' % prefix
        cmd += ''.join('path %s/in/%s -create -parent:%s\n' % (prefix, name, part) for name in missing)
        subprocess.run(['x2cli', '-r'], input=cmd, text=True, check=True, stdout=subprocess.DEVNULL)


class Writer:
    """The stream PREFIX/in/NAME, made on the partition PART and opened append.
    MADE says the stream exists already, as make_streams leaves it.  WAIT waits
    for the open, whose answer sets the position seq reports; a caller that opens
    many streams leaves it False and calls flush on each once all are opening."""

    def __init__(self, conn, prefix, part, name, author, made=False, wait=True):
        self.name = name
        self.author = author
        self.path = '%s/in/%s' % (prefix, name)
        if not made:
            make_streams(prefix, part, [name])
        self.out = conn.write(self.path, mode='append')
        # the stream's end at the open, where this process's edits begin
        self.first = None
        if wait:
            self.out.flush(10)
            self.first = self.out.seq

    def edit(self, layer, key, value):
        """Publish the edit of VALUE, parsed, or a delete when None, under KEY in
        LAYER, and return its edit id."""
        n = self.out.seq
        self.out.publish(record.make_event(self.name, n, self.author, layer, key, value))
        return '%s-%d' % (self.name, n)

    def own(self, edit):
        """Whether EDIT, an edit id, names an edit that this writer published since
        it opened; False for the edits of an earlier process on the same stream,
        and for a writer opened without WAIT."""
        name, _, n = edit.rpartition('-')
        return self.first is not None and name == self.name and n.isdigit() and int(n) >= self.first

    def flush(self, timeout):
        """Wait up to TIMEOUT seconds until every event is in, and return the eof."""
        return self.out.flush(timeout)
