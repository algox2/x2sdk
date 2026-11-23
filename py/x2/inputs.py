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
# Source: py/x2/inputs.py
#

"""The app's inputs to the loop: the lines of a file, and a queue that any
thread may feed.

An input holds the items that have arrived and that the loop has not taken.
The loop takes one item at a time, on its own thread, and hands it to the
app's function for the input, with the Client, so the function may make
requests.  The events those requests cause reach the handler before the loop
takes another item.  The loop takes no item while the input is held (hold), so
an app that waits for pubcredit or for a reopen leaves the rest of its input
where it is.  A thread that serves an input only moves bytes into it, and the
loop's thread alone calls the app and the Client.
"""

import collections
import os
import threading

# The lines an input holds before its reader waits for the loop to take some.
LINES_MAX = 1024
# The bytes one read of a file asks for.
_CHUNK = 1 << 16


class Input:
    """What every input has: its items, which other threads add (_feed) and the
    loop takes (_take), and whether the app holds it."""

    def __init__(self):
        self._lock = threading.Condition()
        self._items = collections.deque()
        self._loop = None
        self._closed = False
        self.held = False

    def hold(self, held=True):
        """Hold the input while HELD, so the loop takes none of its items, and
        release it after.  Call it on the loop's thread."""
        self.held = bool(held)
        if not self.held and self._loop is not None:
            self._loop.wake()

    def _attach(self, loop):
        """The run of LOOP starts taking from this input."""
        with self._lock:
            self._loop = loop
            ready = bool(self._items)
        if ready:
            loop.wake()

    def _detach(self):
        """The run is over: the input drops what is fed to it from now on."""
        with self._lock:
            self._closed = True
            self._loop = None
            self._lock.notify_all()

    def _feed(self, items):
        """Add the list ITEMS for the loop, from any thread, under one hold of
        the lock and with one wake of the loop."""
        with self._lock:
            if self._closed or not items:
                return
            self._items.extend(items)
            loop = self._loop
        if loop is not None:
            loop.wake()

    def _ready(self):
        """True when the loop may take an item now."""
        return not self.held and bool(self._items)

    def _take(self):
        """The next item, which the caller hands to the app, or None when the
        input is held or empty.  A reader that waits for room hears of it."""
        ret = None
        with self._lock:
            if not self.held and self._items:
                ret = self._items.popleft()
                self._lock.notify_all()
        return ret

    def _deliver(self, client, item):
        """Hand ITEM to the app's function for this input."""
        raise NotImplementedError


class Queue(Input):
    """A queue of items, each of which the loop hands to FN(client, item)."""

    def __init__(self, fn):
        super().__init__()
        self._fn = fn

    def put(self, item):
        """Add ITEM to the queue, from any thread.  It never blocks.  An item
        put before the run starts waits for it, and one put after the run
        ended is dropped."""
        self._feed([(item,)])

    def _deliver(self, client, item):
        self._fn(client, item[0])


class Lines(Input):
    """The lines of a file, each of which the loop hands to
    ON_LINE(client, line) as bytes without its newline.  A carriage return
    stays, and an empty line comes too.  A last line without a newline comes as
    a line.  At the end of the file the loop calls ON_END(client, err) once,
    with ERR None, or the OSError that ended the read.  A thread of the input
    reads the file, and waits while the input holds LINES_MAX lines."""

    def __init__(self, f, on_line, on_end=None):
        super().__init__()
        self._f = f
        self._on_line = on_line
        self._on_end = on_end
        self._started = False

    def _attach(self, loop):
        super()._attach(loop)
        if not self._started:
            self._started = True
            threading.Thread(target=self._read, name='x2-lines', daemon=True).start()

    def _deliver(self, client, item):
        kind, value = item
        if kind == 'line':
            self._on_line(client, value)
        elif self._on_end is not None:
            self._on_end(client, value)

    def _read_chunk(self):
        """The next bytes of the file, empty at its end.  A file with a
        descriptor is read with os.read, since a thread blocked inside a
        buffered reader holds its lock, and the interpreter's exit, which closes
        sys.stdin, would wait on it."""
        try:
            fd = self._f.fileno()
        except (AttributeError, OSError, ValueError):
            fd = None
        if fd is not None:
            return os.read(fd, _CHUNK)
        read1 = getattr(self._f, 'read1', None)
        return read1(_CHUNK) if read1 is not None else self._f.read(_CHUNK)

    def _wait_room(self):
        """Wait until the input holds fewer than LINES_MAX lines, or the run is
        over.  Returns False once the run is over."""
        with self._lock:
            while len(self._items) >= LINES_MAX and not self._closed:
                self._lock.wait()
            return not self._closed

    def _read(self):
        """Read the file, and feed each line and then its end."""
        rest = b''
        err = None
        try:
            chunk = self._read_chunk()
            while chunk:
                parts = (rest + chunk).split(b'\n')
                rest = parts.pop()
                self._feed([('line', line) for line in parts])
                if not self._wait_room():
                    return
                chunk = self._read_chunk()
            if rest:
                self._feed([('line', rest)])
        except OSError as e:
            err = e
        self._feed([('end', err)])


def lines(f, on_line, on_end=None):
    """An input of the lines of the file F: see Lines."""
    return Lines(f, on_line, on_end)


def queue(fn):
    """An input that any thread may feed with put(item): see Queue."""
    return Queue(fn)
