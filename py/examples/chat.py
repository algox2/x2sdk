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
# Source: py/examples/chat.py
#

"""A chat room on one X2 stream, written with the py/x2 client.

The room is a stream, and each line said in the room is one record on it.  The
program prints the room from position 0, so a newcomer sees what was said
before, and goes on printing each line as it arrives.  Meanwhile it publishes
each line of stdin as NAME: LINE.  At the end of stdin it waits until its own
lines come back from the room, and exits.  So every line it said is in the
room, and it printed everything up to there.

The chat creates the room when it is missing.
"""

import argparse
import getpass
import os
import sys

# py/, which holds the x2 package and the gen package of its codecs
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import x2  # noqa: E402
from gen import x2_gen  # noqa: E402


def shown(data):
    """Return DATA, a record's bytes, as a terminal shows it and acts on none of
    it: a control character other than tab, DEL and a C1 control are written as
    \\xHH, and a byte of no UTF-8 character as its own escape."""
    text = data.decode('utf-8', 'backslashreplace')
    return ''.join('\\x%02x' % ord(c) if c != '\t' and (ord(c) < 0x20 or 0x7f <= ord(c) < 0xa0) else c
                   for c in text)


class Chat:
    """The chat's state, which only its handlers touch.

    ROOM is the room's stream and NAME the name lines are said as.  SID is the
    room's id once the open answered, and HISTORY the room's eof at that first
    answer: the chat prints the room through there before it may exit.  NEXT is
    the seqno of this chat's next record.  UNSENT holds the lines not published
    yet, and PENDING the lines published and not yet back from the room.  SEEN
    is the position past the last record printed, and DONE says stdin ended."""

    def __init__(self, room, name):
        self.room = room
        self.name = name.encode()
        self.out = sys.stdout.buffer
        self.admin = x2.Admin()
        self.create_rid = None
        self.open_rid = None
        self.fetch_rid = None
        self.sid = None
        self.history = 0
        self.next = 0
        self.unsent = []
        self.pending = []
        self.seen = 0
        self.done = False

    def handle(self, c, e):
        """Take one event of the room."""
        for end in self.admin.handle(e):
            self.created(c, end)
        if isinstance(e, x2.AuthOk) and self.create_rid is None:
            # a create leaves a room that exists as it is, so every member
            # creates the room it joins, and opens it when the create ends
            self.create_rid = c.rid()
            ref = self.admin.create_stream(c, self.create_rid, self.room)
            if ref is not None:
                raise x2.Refused('the client refused the create: %s'
                                 % x2_gen.Refusal_why_Print(ref.why))
        elif isinstance(e, x2.Opened) and e.rid == self.open_rid:
            self.opened(c, e)
        elif isinstance(e, x2.OpenEnd) and e.rid == self.open_rid and self.sid is None:
            raise x2.Refused('no stream matches %s' % self.room)
        elif isinstance(e, x2.Records) and e.rid == self.fetch_rid:
            self.records(c, e)
        elif isinstance(e, x2.PubRoom) and e.sid == self.sid:
            self.publish(c)
        elif isinstance(e, x2.WriteEnd) and e.rid == self.open_rid:
            raise x2.Refused('the room closed under the chat: %s' % (e.text or e.closereason))
        elif isinstance(e, x2.FetchEnd) and e.rid == self.fetch_rid:
            raise x2.Refused('the read of the room ended: %s' % (e.text or e.retcode))
        elif isinstance(e, x2.GwError) and e.rid in (self.open_rid, self.fetch_rid):
            raise x2.Refused('the gateway refused: %s' % e.text)

    def created(self, c, end):
        """The room's create ended.  The x2cli library opens the room again
        after a lost connection, so the chat opens it once.  A create that a
        lost connection ended goes again at the next login."""
        if isinstance(end.err, x2.AdminLost):
            self.create_rid = None
        elif end.err is not None:
            raise end.err
        else:
            self.open_rid = c.rid()
            c.open(self.open_rid, self.room, 'lane')

    def opened(self, c, e):
        """The room opened, or opened again after a lost connection.  The first
        answer starts the read of the room from position 0, which follows its
        tail.  Every answer says where this chat's next record goes, and the
        lines that did not come back yet go again from there."""
        if self.sid is None:
            self.sid = e.sid
            self.history = e.eof
            self.fetch_rid = c.rid()
            c.fetch(self.fetch_rid, self.sid, 0, x2.TAIL, x2.fetch_flags(acklevel=1))
        self.next = e.eof
        self.unsent = self.pending + self.unsent
        self.pending = []
        self.publish(c)

    def records(self, c, e):
        """Print each line of a record, and take this chat's own lines off
        PENDING as they come back.  A record below HISTORY is history, so an
        old line equal to one said now is no echo of it."""
        for rec in e.messages(self.sid):
            self.out.write(shown(rec.data).encode() + b'\n')
            self.seen = rec.seq + 1
            if self.pending and rec.seq >= self.history and rec.data == self.pending[0]:
                self.pending.pop(0)
        self.out.flush()
        self.leave_maybe(c)

    def line(self, c, line):
        """Say one line of stdin."""
        self.unsent.append(self.name + b': ' + line.rstrip(b'\r'))
        self.publish(c)

    def end(self, c, err):
        """Stdin ended: leave once the chat's lines came back."""
        self.done = True
        self.leave_maybe(c)

    def publish(self, c):
        """Publish the unsent lines from the next seqno.  Pubcredit may take
        some of them only, and PubRoom then publishes the rest.  A room that is
        not open on a connection takes none, and its next answer publishes
        them."""
        if self.sid is None or not self.unsent:
            return
        ref = c.publish(self.sid, self.next, [x2.raw(t) for t in self.unsent])
        nsent = len(self.unsent)
        if ref is not None and ref.why in (x2_gen.Refusal_why_no_room, x2_gen.Refusal_why_not_open):
            nsent = ref.seq - self.next
        elif ref is not None:
            raise x2.Refused('the client refused the publish: %s'
                             % x2_gen.Refusal_why_Print(ref.why))
        self.pending += self.unsent[:nsent]
        del self.unsent[:nsent]
        self.next += nsent

    def leave_maybe(self, c):
        """Leave once stdin ended, the room's history is printed, and every line
        said here came back."""
        if self.done and self.sid is not None and self.seen >= self.history \
                and not self.unsent and not self.pending:
            c.leave()


def main():
    """Parse the command line, chat until the end of stdin, and return the exit
    code."""
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('-gw', '--gw', required=True,
                        help='gateway x2 port, host:port or :port on this host')
    parser.add_argument('-room', '--room', default='/public/chat', help='the stream of the room')
    parser.add_argument('-name', '--name', default=getpass.getuser(), help='name to say lines as')
    parser.add_argument('-token', '--token', default=None, help='bearer token; none chats as anon')
    args = parser.parse_args()
    chat = Chat(args.room, args.name)
    try:
        x2.run(x2.Options(args.gw, token=args.token), chat.handle,
               [x2.lines(sys.stdin.buffer, chat.line, chat.end)])
    except x2.X2Error as e:
        print('chat: %s' % e, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
