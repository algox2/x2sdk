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
# Source: py/x2/aio.py
#

"""The loop on asyncio: x2.aio.run is x2.run on the running event loop.

    await x2.aio.run(opts, handler, inputs)

It takes the same Options, handler and inputs as x2.run, and calls the
handler and the input functions from asyncio callbacks on the event loop's
thread, one input at a time, each to completion.  So other tasks of the app run
beside it.  A task reaches the x2cli library through an input: it puts an item
on an x2.queue, and the queue's function makes the request on the loop.  It
returns when the app left, and raises the end reason otherwise, or what a
handler or an input function raised.
"""

import asyncio

from .loop import TICK, Loop


class _AioLoop(Loop):
    """The loop on asyncio: a reader and a writer callback per connection, a
    timer for the clock, and a callback for the items of the inputs."""

    def __init__(self, opts, handler, inputs):
        super().__init__(opts, handler, inputs)
        self.aloop = None
        self.finished = None
        self.timer = None
        self.woken = False

    def _watch(self, link, read, write):
        fd = link.sock.fileno()
        if read != link.read:
            if read:
                self.aloop.add_reader(fd, self._readable, link)
            else:
                self.aloop.remove_reader(fd)
        if write != link.write:
            if write:
                self.aloop.add_writer(fd, self._writable, link)
            else:
                self.aloop.remove_writer(fd)
        link.read = read
        link.write = write

    def _readable(self, link):
        self.on_readable(link)
        self.service()

    def _writable(self, link):
        self.on_writable(link)
        self.service()

    def wake(self):
        if not self.woken:
            self.woken = True
            try:
                self.aloop.call_soon_threadsafe(self._woken)
            except RuntimeError:
                pass

    def _woken(self):
        self.woken = False
        self.service()
        if self.busy() and not self.done:
            self.wake()

    def _tick(self):
        self.service()
        if not self.done:
            self.timer = self.aloop.call_later(TICK, self._tick)

    def _done(self):
        if not self.finished.done():
            self.finished.set_result(None)

    async def run(self):
        self.aloop = asyncio.get_running_loop()
        self.finished = self.aloop.create_future()
        try:
            self.begin()
            self.service()
            if not self.done:
                self.timer = self.aloop.call_later(TICK, self._tick)
                if self.busy():
                    self.wake()
                await self.finished
        finally:
            if self.timer is not None:
                self.timer.cancel()
            self.finish()
        return self.result()


async def run(opts, handler, inputs=()):
    """Run the x2cli library with OPTS on the running event loop until it ends;
    see x2.run."""
    return await _AioLoop(opts, handler, inputs).run()
