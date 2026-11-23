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
# Source: py/x2write.py
#

"""The Python x2write: it takes the C++ x2write's command line and does what that
x2write does with it, so a test may run either.  It publishes each line of its
input as one record on a stream, skipping an empty line, closes the stream at
the end of the input, and exits once the gateway answers the close, which says
that the gateway sequenced every record.  It carries the options below and
refuses any other.

    x2write.py [-gw:<gateways>] [<stream>] [-mode:lane] [-payload:text] [-in_file:FILE]
               [-max_batch_size:N] [-printacks:N] [-q] [-conn_max_retry:N]
               [-conn_backoff:SEC] [-conn_timeout:SEC] [-token:TOKEN] [-user:USER] [-r] [-env:ENV]

The stream defaults to /public/anon.  -max_batch_size is taken and changes
nothing the gateway sees.  A record the gateway refuses, and a close of the
stream by the gateway, end the tool with the C++ x2write's line for it, also
while the tool waits for input.  After a lost connection the x2cli library
opens the stream again, and the tool judges the eof that the reopen answers as
the C++ x2write does, when the answer arrives: an eof below the records it
sent ends it at the gap, and any other eof prints resume_unverified and
publishes on from there.  A line keeps every byte but its newline, as the C++
x2write's does.  Its connection prints the C++ x2write's connect lines on
stderr (x2tool).  It runs on the loop (x2.run), and its handler stands for the
hooks of the C++ x2write (cpp/x2write/main.cpp)."""

import sys

from gen import x2_gen

import x2
import x2tool
from algo_lib import keyval

GAP = 'records published into the outage reached no sequencer'
UNVERIFIED = 'a lane eof counts every writer, so this resume cannot confirm the stream is whole'


class Write:
    """The writer, as the C++ x2write's hooks take it.  It opens the stream at
    the first login and reads its input once the open ends.  It publishes each
    line as one record at the next seqno, and closes the stream at the end of
    the input.

    NAME is the stream, and INPUT the lines input, which the writer holds while
    a record would have to wait: before the open ends, while the stream is not
    open on a connection, and while pubcredit holds a publish back.  SID is the
    stream's id, and NEXT the seqno of the next record, past the last one sent,
    which the answer to every open or reopen sets.  UNSENT holds the records
    read and not sent yet."""

    def __init__(self, name, log):
        self.name = name
        self.log = log
        self.input = None
        self.rid = None
        self.sid = None
        self.next = 0
        self.unsent = []
        self.open_err = None
        self.opened = False
        self.up = False
        self.stalled = False
        self.eof = False
        self.closing = False

    def handle(self, c, e):
        """Take event E (the C++ x2write's h_auth_ok and h_msg)."""
        if isinstance(e, x2.AuthOk) and self.rid is None:
            self.rid = c.rid()
            self.refused(c.open(self.rid, self.name, 'lane'), 'open')
        elif isinstance(e, x2.Opened) and e.rid == self.rid:
            self.answer(c, e)
        elif isinstance(e, x2.OpenEnd) and e.rid == self.rid and not self.opened:
            if self.sid is None:
                raise self.open_err or x2.Refused('no stream matches %s' % self.name)
            self.opened = True
            self.fdin_read(c)
        elif isinstance(e, x2.GwError) and e.rid == self.rid and e.sid is None:
            err = x2.Refused('gateway error reason %d: %s' % (e.reason, e.text), event=e)
            self.open_err = self.open_err or err
        elif isinstance(e, x2.Disconnected):
            self.up = False
            self.fdin_read(c)
        elif isinstance(e, x2.PubRoom) and e.sid == self.sid:
            self.stalled = False
            self.fdin_read(c)
        elif isinstance(e, x2.Rejected) and e.sid == self.sid:
            self.rejected(e)
        elif isinstance(e, x2.WriteEnd) and e.rid == self.rid and e.sid == self.sid:
            self.write_end(e)
        elif isinstance(e, x2.Closed) and e.sid == self.sid:
            self.closed(c, e)

    def refused(self, ref, what):
        """Raise the refusal REF of the request WHAT, when the x2cli library
        refused it."""
        if ref is not None:
            raise x2.Refused('the client refused the %s: %s'
                             % (what, x2_gen.Refusal_why_Print(ref.why)))

    def answer(self, c, e):
        """The open answered the stream, or a reopen answered it again
        (In_GUOpenStreamResponseMsg).  The first answer gives the stream and the
        seqno to publish from.  An answer for a stream the writer holds already
        is a reopen after a lost connection.  It ends the tool when the eof is
        below the records sent, since those reached no sequencer.  Otherwise
        the tool says it cannot confirm the resume, since a lane eof counts
        every writer, and publishes on from the eof."""
        if self.sid is not None and e.sid != self.sid:
            # another stream that the open's name selects: the tool writes the
            # first one only
            return
        if self.sid is None:
            self.sid = e.sid
        elif e.eof < self.next:
            raise x2tool.ToolExit('x2write.gap' + keyval('name', self.name)
                                  + keyval('held', e.eof) + keyval('sent', self.next)
                                  + keyval('nrecord', self.next - e.eof) + keyval('comment', GAP))
        else:
            print('x2write.resume_unverified' + keyval('name', self.name) + keyval('held', e.eof)
                  + keyval('sent', self.next) + keyval('comment', UNVERIFIED),
                  file=sys.stderr, flush=True)
        self.next = e.eof
        self.up = True
        self.fdin_read(c)

    def line(self, c, line):
        """A line of the input: publish it as one record, and skip it when it is
        empty."""
        if line:
            self.unsent.append(x2.raw(line))
            self.fdin_read(c)

    def end(self, c, err):
        """The input ended (cd_fdin_eof_Step): close the stream once every record
        went out.  An input that ended in error ends the tool."""
        if err is not None:
            raise x2tool.ToolError('input ended in error, so not all of it was published: %s'
                                   % err)
        self.eof = True
        self.fdin_read(c)

    def fdin_read(self, c):
        """Publish the records not sent yet, from the next seqno, while the
        stream is open on a connection and pubcredit has room
        (cd_fdin_read_Step).  A refusal for room keeps the records from the one
        it names, and PubRoom publishes them; a refusal because the stream is
        not open waits for the reopen's answer.  Hold the input while a record
        would wait, and close the stream once the input ended and every record
        went out (CloseStreams)."""
        while self.unsent and self.opened and self.up and not self.stalled:
            ref = c.publish(self.sid, self.next, self.unsent)
            if ref is None:
                self.next += len(self.unsent)
                self.unsent = []
            elif ref.why == x2_gen.Refusal_why_no_room:
                del self.unsent[:ref.seq - self.next]
                self.next = ref.seq
                self.stalled = True
            elif ref.why == x2_gen.Refusal_why_not_open:
                self.up = False
            else:
                self.refused(ref, 'publish')
        self.input.hold(not (self.opened and self.up and not self.stalled))
        if self.eof and self.opened and not self.unsent and not self.closing:
            self.closing = True
            self.refused(c.close_stream(self.sid), 'close')

    def rejected(self, e):
        """The gateway refused a record (In_GUAckMsg).  A record refused as a
        duplicate counts as published, as the C++ x2write takes it; any other
        refusal ends the tool."""
        if e.reason != x2_gen.Reason_Duplicate_seqno:
            raise x2.Refused('publish seq %d rejected, reason %d' % (e.beg, e.reason), event=e)

    def write_end(self, e):
        """The gateway closed the stream under the writer, or refused its write
        reopen: no record of the tool's can land any more, and the tool ends."""
        if e.why == x2_gen.UAWriteEndMsg_why_closed:
            raise x2.Refused('stream closed by the gateway, reason %d' % e.closereason, event=e)
        raise x2.Refused('the stream could not be opened again: gateway error reason %d: %s'
                         % (e.reason, e.text), event=e)

    def closed(self, c, e):
        """The stream closed (In_GUCloseStreamMsg).  The answer to the tool's own
        close says the gateway sequenced every record, and the tool leaves.  A
        preempt ends the tool."""
        if e.reason == x2_gen.Closereason_userreq and self.closing:
            self.log.leave(c)
        else:
            raise x2.Refused('stream closed by the gateway, reason %d' % e.reason, event=e)


def run():
    """Read the command line and publish the input."""
    cmd = x2tool.parse(sys.argv[1:], ['gw', 'stream', 'mode', 'payload', 'in_file', 'max_batch_size',
                                      'printacks', 'q', 'conn_max_retry', 'conn_backoff',
                                      'conn_timeout', 'token', 'user', 'r', 'env'])
    streams = cmd.list('stream') + cmd.pos
    if len(streams) > 1:
        raise x2tool.ToolError('one stream to write, got %d' % len(streams))
    stream = streams[0] if streams and streams[0] else '/public/anon'
    if cmd.str('mode', 'lane') != 'lane':
        raise x2tool.ToolError('-mode:%s is not supported' % cmd.str('mode', ''))
    if cmd.str('payload', 'text') != 'text':
        raise x2tool.ToolError('-payload:%s is not supported' % cmd.str('payload', ''))
    # the C++ x2write prints acks unless told not to, and this one prints none
    printacks = cmd.str('printacks', 'Y')
    if printacks not in ('N', 'false', '0'):
        raise x2tool.ToolError('-printacks:%s is not supported; pass -printacks:N' % printacks)
    path = cmd.str('in_file', '-')
    src = sys.stdin.buffer if path == '-' else open(path, 'rb')
    log = x2tool.ConnLog('x2write', cmd.bool('q'))
    w = Write(stream, log)
    w.input = x2.lines(src, w.line, w.end)
    w.input.hold()
    try:
        x2tool.run(x2tool.options(cmd, 'lb', 'x2write'), log, w.handle, [w.input])
    finally:
        if src is not sys.stdin.buffer:
            src.close()


if __name__ == '__main__':
    x2tool.main('x2write', run)
