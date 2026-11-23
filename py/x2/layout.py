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
# Source: py/x2/layout.py
#

"""LayoutStore stores the openacr layouts of an app's messages on /sys/schema
and registers each with the cluster, as x2write -payload:layout does.  The
office gives a layout a type number only once /sys/schema holds it, so the
store waits for its records to commit at the cluster's acklevel before it
registers them.  Writing /sys/schema is an operator's grant, so a store whose
app holds none registers the layouts that an operator stored before.  The app
then hears Appmsg for each layout, and publishes its messages once the layout
has its number."""

import lib_x2prot
from gen import x2_gen


def _frame(msg):
    """The wire form of MSG as bytes."""
    buf = bytearray(msg.size())
    msg.encode_into(buf)
    return bytes(buf)


class LayoutStore:
    """Stores layouts on /sys/schema and registers them.  Hand it every event
    of the client (handle) ahead of the app, and act on the events it returns.
    TEXTS are the canonical texts of openacr layouts, str, such as the OPENACR
    attribute of a message class of the Python codec.  A text whose first row
    is no gendb.msg row raises ValueError.  Its open of /sys/schema and its
    fetch of the stream's last record take their request ids from the
    client's rid()."""

    def __init__(self, *texts):
        self._texts = list(texts)
        self._records = []
        for t in texts:
            msg = lib_x2prot.read_msg(lib_x2prot.get_openacr_first_row(t))
            if msg is None:
                raise ValueError("a layout's first row is no gendb.msg row")
            schema = x2_gen.SchemaMsg(kind=x2_gen.Schemakind(x2_gen.Schemakind_openacr),
                                      name=msg.ctype.encode(), text=t.encode())
            sid = lib_x2prot.get_schema_id(x2_gen.Schemakind_openacr, msg.ctype, t)
            keyed = x2_gen.KeyedMsg(key=lib_x2prot.schema_id_text(sid).encode(), payload=_frame(schema))
            self._records.append(_frame(keyed))
        self._rid = None
        self._fetch_rid = None
        self._sid = None
        self._acklevel = 0
        self._commit_eof = 0  # the eof the last sync answered; 0 until one answers
        self._fetch_eof = 0  # the eof whose last record the fetch out reads; 0 when none is out
        self._fetched = False  # the fetch out delivered its record
        self._registered = False

    def _fetch(self, c):
        """Fetch the last record the sync answered, [_commit_eof-1,
        _commit_eof) of /sys/schema, at the cluster's acklevel.  The gateway
        delivers it once it commits at that level, and the fetch then ends."""
        self._fetch_eof = self._commit_eof
        self._fetched = False
        flags = x2_gen.FetchFlags()
        flags.acklevel = self._acklevel
        c.fetch(self._fetch_rid, self._sid, self._commit_eof - 1, self._commit_eof, flags)

    def _register(self, c):
        """Register every layout once."""
        self._registered = True
        for t in self._texts:
            c.appmsg_register(t)

    def handle(self, c, e):
        """Take event E of client C, and return the events the app acts on.
        The store's own events -- the open of /sys/schema, its sync, its fetch
        and its close -- return none.  The first login opens /sys/schema in
        lane mode.  An open that ends with no write answer, as the gateway
        refuses it to a principal that holds no grant to write /sys/schema,
        registers every layout without storing it, and the gateway's refusal
        of the open stays the store's.  Each write answer of the open
        publishes every layout from the eof it gives, and syncs.  A sync
        answer says only that the records are sequenced, and the office reads
        a layout through a key query that finds committed records.  So the
        store fetches the last record the sync answered at the cluster's
        acklevel, and the gateway delivers it once it commits there.  A fetch
        that ends with retcode 0 and delivered that record registers every
        layout once, and the store lets /sys/schema go.  A fetch that ends
        otherwise registers nothing.  The reopen that the x2cli library makes
        answers the open again, the store publishes and syncs again, and the
        next sync answer fetches again.  The gateway's refusal of the fetch,
        a GwError under its id, is that fetch's end.  A sync answer with eof 0
        says the gateway took no record, and registers at once, so the
        office's refusal reaches the app."""
        kind = e.kind
        mine = self._rid is not None and getattr(e, 'rid', None) == self._rid
        stream = self._sid is not None and getattr(e, 'sid', None) == self._sid
        fetch = self._fetch_rid is not None and getattr(e, 'rid', None) == self._fetch_rid
        out = []
        if kind == 'authok':
            self._acklevel = e.acklevel
            if self._rid is None:
                self._rid = c.rid()
                self._fetch_rid = c.rid()
                c.open(self._rid, '/sys/schema', 'lane')
            out.append(e)
        elif kind == 'opened' and mine:
            if e.write and not self._registered:
                self._sid = e.sid
                c.publish(self._sid, e.eof, self._records)
                c.sync(self._sid)
        elif kind == 'gwerror' and mine:
            pass
        elif kind == 'openend' and mine and self._sid is None and not self._registered:
            # no write answer: the layouts are an operator's to store, and the
            # office numbers the ones /sys/schema holds already
            self._register(c)
        elif kind in ('openend', 'writeend') and mine:
            pass
        elif kind == 'syncend' and stream:
            if e.why == x2_gen.UASyncEndMsg_why_answered and not self._registered and e.eof == 0:
                # /sys/schema holds nothing after the publish, so the gateway
                # took no record; registering lets the office's refusal reach
                # the app through Appmsg
                self._register(c)
                c.close_open(self._rid)
            elif e.why == x2_gen.UASyncEndMsg_why_answered and not self._registered:
                self._commit_eof = e.eof
                # the x2cli library carries a fetch across a lost connection,
                # so a fetch still out reads the records of an earlier sync,
                # and its end fetches again
                if not self._fetch_eof:
                    self._fetch(c)
        elif kind == 'records' and fetch:
            # the fetch's range holds that one record
            self._fetched = True
        elif kind == 'fetchend' and fetch and not self._fetch_eof:
            # the end of a fetch that a refusal already ended
            pass
        elif kind == 'fetchend' and fetch:
            ok = e.retcode == 0 and self._fetched
            stale = self._fetch_eof != self._commit_eof
            self._fetch_eof = 0
            if ok and not self._registered:
                self._register(c)
                c.close_open(self._rid)
            elif not self._registered and stale:
                self._fetch(c)
        elif kind == 'gwerror' and fetch:
            # the gateway refused the fetch, and the error is its end: it
            # registers nothing, and the next sync answer fetches again, or
            # this one does when a newer sync answered meanwhile
            stale = self._fetch_eof != self._commit_eof
            self._fetch_eof = 0
            if not self._registered and stale:
                self._fetch(c)
        elif kind == 'gap' and fetch:
            pass
        elif kind in ('closed', 'rejected') and stream:
            pass
        else:
            out.append(e)
        return out
