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
# Source: py/x2/keyread.py
#

"""The key read: a read of a key address, which asks a stream's index for the
newest record of each key in a range, or for the history of one key.

The x2cli contract leaves queries to the layer above open, read and write, so
KeyRead is a type that runs in the loop beside the app (txt/rule/sdk.md), as
the C++ x2read and x2cli read a key address.  It opens the address's streams
for read through the Client, sends its queries with Client.send, and learns
their answers from the events the app's handler passes it.

A range is read a page at a time.  A page holds the records of up to 256 keys,
in key order, and a full page closes with the key the next page starts at.  A
key deleted in the range sends nothing.  After a lost connection the x2cli
library opens the streams again, and the page that was out is asked again, so
its records may arrive twice.
"""

from gen import algo_gen, x2_gen

import lib_x2prot

from . import events as ev
from .error import Refused
from .events import msg_type as _type

# the most keys one page answers
PAGE_KEYS = 256


def _key(key):
    """KEY, bytes, as the frame of one x2.Key."""
    msg = x2_gen.Key(key=key)
    buf = bytearray(msg.size())
    msg.encode_into(buf)
    return bytes(buf)


class _Stream:
    """One stream the open answered: SID its id, NAME its path, KS the key part of the address,
    an x2_gen.Keyspec, BEG and END the bytes of the key range left to read, of
    which BEG moves to each page's resume key, RID the request id of the query
    that is out, None when none is, and MORE that the last page closed with a
    resume key."""

    __slots__ = ('sid', 'name', 'ks', 'beg', 'end', 'rid', 'more')

    def __init__(self, sid, name, ks):
        self.sid = sid
        self.name = name
        self.ks = ks
        self.beg = ks.beg.encode()
        self.end = ks.end.encode()
        self.rid = None
        self.more = False


class KeyRead:
    """A read of the key address ADDR, as the C++ x2read takes it: name[key],
    name[prefix%], name[a]..[b], name[], name:index[...] or
    name[key]@<histrange>.  A malformed address, a key follow
    (name[key]@..) and a history window on a prefix raise ValueError.

    Call start once the client has logged in, and pass every event to handle,
    which returns True for an event that belongs to the read.  ON_REC(c, rec)
    takes each record, an x2.Rec with positions on the stream it was read from,
    and ON_END(c, err) is called once, with err None when every stream's last
    page has arrived and an x2.Refused when the gateway refused the read.  The
    read releases its open when it ends."""

    def __init__(self, addr, on_rec, on_end):
        ok, name, rng, ks = lib_x2prot.split_key_addr(addr)
        if not ok or not ks.keyed or rng:
            raise ValueError('bad key address %s: it takes name[key], name[prefix%%], name[key]@hist, '
                             'name[a]..[b], name[] or name:index[...], with no position range' % addr)
        if lib_x2prot.key_follow_q(ks):
            raise ValueError('key follow %s: read it with the C++ x2read' % addr)
        if ks.hist and not lib_x2prot.key_hist_window_maybe(ks.histrange)[0]:
            raise ValueError("bad history range %s: a key's history takes N, N..M, ..M, -N.. or eof-1"
                             % ks.histrange)
        if ks.hist and ks.prefix:
            raise ValueError("bad history range %s: a history window names one key; a prefix reads each "
                             "key's newest value, and @.. follows it" % ks.histrange)
        lib_x2prot.key_addr_range(ks)
        self.addr = addr
        self.name = name
        self.ks = ks
        self.on_rec = on_rec
        self.on_end = on_end
        self.open_rid = None
        self.open_ended = False
        self.streams = []
        self.over = False

    def start(self, c):
        """Open the address's streams for read.  Each stream sends its first
        query once the open ends."""
        self.open_rid = c.rid()
        ref = c.open(self.open_rid, self.name, 'read')
        if ref is not None:
            self._end(c, Refused('the client refused the open: %s' % x2_gen.Refusal_why_Print(ref.why)))

    def handle(self, c, e):
        """Take event E when it answers the read, and return whether it did."""
        ret = False
        if self.over:
            pass
        elif isinstance(e, ev.Opened) and e.rid == self.open_rid:
            ret = True
            self._opened(c, e)
        elif isinstance(e, ev.OpenEnd) and e.rid == self.open_rid:
            ret = True
            self._open_end(c, e)
        elif isinstance(e, ev.GwError) and self._mine(e.rid):
            ret = True
            self._end(c, Refused('gateway error reason %d: %s' % (e.reason, e.text), event=e))
        elif isinstance(e, ev.GwMsg):
            ret = self._gw_msg(c, e)
        return ret

    def path_of(self, sid):
        """The path the open answered for stream SID, a stream id with the lane
        taken off, or an empty string for a stream the read did not open."""
        return next((s.name for s in self.streams if s.sid == sid), '')

    def _mine(self, rid):
        """Whether RID is the read's open or one of the queries it has out."""
        return rid is not None and (rid == self.open_rid or any(s.rid == rid for s in self.streams))

    def _opened(self, c, e):
        """An answer to the open: a new stream joins the read.  The answer that
        follows a lost connection asks again for the page that was out, since
        the lost session took its answer with it."""
        s = next((s for s in self.streams if s.sid == e.sid), None)
        if s is None:
            self.streams.append(_Stream(e.sid, e.name, self.ks))
        elif s.rid is not None:
            self._query(c, s)

    def _open_end(self, c, e):
        """The open ended: each stream sends its first query.  An open that the
        gateway refused, or that answered no stream, ends the read."""
        self.open_ended = True
        if e.retcode != 0:
            self._end(c, Refused('the open of %s ended: %s' % (self.name, e.text)))
        elif not self.streams:
            self._end(c, Refused('no stream matches %s' % self.name))
        else:
            for s in self.streams:
                self._query(c, s)

    def _query(self, c, s):
        """Send stream S's next query under a new request id: the history of the
        key KS.BEG names, or the next page of its key range."""
        s.rid = c.rid()
        s.more = False
        index = algo_gen.Smallstr50(ch=s.ks.index.encode())
        if s.ks.hist:
            _, lastn, start, end = lib_x2prot.key_hist_window_maybe(s.ks.histrange)
            msg = x2_gen.UGQueryIndexRecMsg(request_id=c.request_id(s.rid), stream_id=x2_gen.StreamId(s.sid),
                                            index=index, lastn=lastn, start=start, end=end, key=s.beg)
        else:
            msg = x2_gen.UGQueryRangeMsg(request_id=c.request_id(s.rid), stream_id=x2_gen.StreamId(s.sid),
                                         index=index, max_key=PAGE_KEYS,
                                         bound=_key(s.beg) + _key(s.end))
        c.send(msg)

    def _gw_msg(self, c, e):
        """A gateway message the x2cli library passes through: a record of a
        query's answer, or the end of a query.  Return whether it was one of
        the read's."""
        typ = _type(e.msg)
        ret = False
        if typ == x2_gen.GUQueryRecMsg.TYPE:
            m = x2_gen.GUQueryRecMsg.decode(e.msg)
            s = next((s for s in self.streams if s.rid == m.request_id.value), None)
            ret = s is not None
            if s is not None:
                self._rec(c, s, bytes(m.rec))
        elif typ == x2_gen.GUEndRequestMsg.TYPE:
            m = x2_gen.GUEndRequestMsg.decode(e.msg)
            s = next((s for s in self.streams if s.rid == m.request_id.value), None)
            ret = s is not None
            if s is not None:
                self._query_end(c, s, m)
        return ret

    def _rec(self, c, s, rec):
        """One record REC of stream S's answer.  An x2.Key is the key the next
        page starts at, and an x2.Txnmsg holds the key's record."""
        typ = _type(rec)
        if typ == x2_gen.Key.TYPE:
            s.beg = bytes(x2_gen.Key.decode(rec).key)
            s.more = True
        elif typ == x2_gen.Txnmsg.TYPE:
            for r in ev.Records(s.rid, 0, rec).messages(s.sid):
                self.on_rec(c, r)

    def _query_end(self, c, s, m):
        """Stream S's query ended: a page that closed with a resume key is
        followed by the next page, and the read ends once every stream is
        read.  A refused query ends the read."""
        s.rid = None
        if m.retcode != 0:
            self._end(c, Refused('the key read of %s ended: %s' % (self.name, bytes(m.text).decode(errors='replace'))))
        elif s.more:
            self._query(c, s)
        elif all(t.rid is None for t in self.streams):
            self._end(c, None)

    def _end(self, c, err):
        """End the read, once: release its open, and tell the app."""
        if not self.over:
            self.over = True
            if self.open_rid is not None:
                c.close_open(self.open_rid)
            self.on_end(c, err)
