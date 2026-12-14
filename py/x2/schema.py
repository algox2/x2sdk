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
# Source: py/x2/schema.py
#

"""The schema loader of an app that reads fields of app messages, as lib_x2cli's
schema.cpp loads them, and the field reader, as its field.cpp reads one.

A record of an app message carries the cluster's type number of its layout.
/sys/schema keeps the x2db.appmsg row of each number under appmsg/<type>, and
the row names the layout's id, under which /sys/schema keeps the layout's text.
A reader that meets a number it has not met asks /sys/schema for the row, then
for the layout, with one key query each, and holds back the records that need
them until both settle.

The loader runs in the loop beside the app, as Admin does; the contract of the
x2cli library leaves schemas out (txt/x2/x2cli.md, Out of scope).  The app
hands it every event, and acts on the events it returns: the event itself, none
while the event waits behind a record that needs a schema, or the events a
settled schema releases, in the order they came.

A schema to ask for while max_schema_miss key queries are out or queued gets no
entry: the record parks for room, and the settle of any query delivers it again.
Past max_schema_miss unknown entries that no parked record pins, the oldest is
deleted, so a writer that names fresh schema ids grows the loader by at most
max_schema_miss unknown entries plus those the parked records name (lib_x2cli's
FDb.max_schema_miss, zd_schema_unknown and zd_park_room).

A field read looks through the X2 wrappers around the payload: @key of a keyed
message, @<name> of a header.  An app's openacr message reads by its layout.  A
JSON or Avro body is not decoded here yet, and reads as unparsed."""

import collections
import struct
import time

import algo_lib
import lib_x2prot
from gen import algo_gen, lib_x2cli_gen, x2_gen

from . import events as ev

_HDR = struct.Struct('<II')

# the states of a schema the loader knows of
_ASK = 'ask'            # waits for /sys/schema to open, to be asked for
_ASKED = 'asked'        # its key query is out
_KNOWN = 'known'        # /sys/schema holds it
_UNKNOWN = 'unknown'    # /sys/schema holds none, or the read of it failed


class _Entry:
    """One schema the loader knows of (lib_x2cli's FSchema): a layout filed by
    its own id, or the record of a cluster type number APPTYPE, filed by
    lib_x2prot.get_appmsg_schema_id of the number, which names the layout the
    office gave the number."""

    def __init__(self, sid, apptype):
        self.sid = sid
        self.apptype = apptype
        self.state = _ASK
        self.unknown_at = 0.0  # the clock's reading when the entry last settled unknown
        self.answered = False  # the gateway answered the key query (FSchema.answered)
        self.pins = 0          # the parked events whose last walk names it (FSchema.zd_pin)
        self.settling = False  # _settle hands on its parks (FSchema.settling)
        self.rid = None
        self.layout_id = None
        self.msg = None
        self.fields = []
        self.waiting = []

    def settled(self):
        return self.state in (_KNOWN, _UNKNOWN)


class _Held:
    """One event held on a park (lib_x2cli's FParked).  PINS lists the entries
    its last walk pinned (FParked.zd_pin), oldest first.  ARRIVED is when the
    event came (FParked.arrived_at), for _stale."""

    __slots__ = ('event', 'arrived', 'pins')

    def __init__(self, event, arrived):
        self.event = event
        self.arrived = arrived
        self.pins = []


class _Park:
    """The events of one request held back (lib_x2cli's FPark), in the order
    they came, as _Held, behind the first that needs a schema still missing."""

    def __init__(self, key, wait):
        self.key = key
        self.events = []
        self.wait = wait


def _frames(buf):
    """The frames BUF holds back to back, up to the first that does not frame."""
    out = []
    pos = 0
    while len(buf) - pos >= 8:
        _, length = _HDR.unpack_from(buf, pos)
        if length < 8 or pos + length > len(buf):
            break
        out.append(bytes(buf[pos:pos + length]))
        pos += length
    return out


def _first_frame(buf):
    """The first frame of BUF, a view of it with no copy, or None when BUF does
    not start with one (what _frames returns first, without reading the rest)."""
    if len(buf) < 8:
        return None
    _, length = _HDR.unpack_from(buf, 0)
    return None if length < 8 or length > len(buf) else memoryview(buf)[:length]


def _decode(codec, buf):
    """CODEC's decode of BUF, or None when BUF is not one of its messages."""
    try:
        return codec.decode(buf) if len(buf) >= 8 and _HDR.unpack_from(buf)[0] == codec.TYPE else None
    except (ValueError, struct.error):
        return None


def _absent(reason):
    """A Fieldval absent for the lib_x2cli_gen.Absent_ value REASON."""
    return lib_x2cli_gen.Fieldval(absent=lib_x2cli_gen.Absent(reason))


def _string(text):
    """A Fieldval that holds the string TEXT, bytes."""
    return lib_x2cli_gen.Fieldval(kind=lib_x2cli_gen.Fieldkind(lib_x2cli_gen.Fieldkind_string),
                                  str=bytes(text).decode('utf-8', 'replace'))


def fieldval_text(val):
    """VAL, a lib_x2cli_gen.Fieldval, as the C++ code prints a lib_x2cli.Fieldval
    row, as x2read -field prints it."""
    return 'lib_x2cli.Fieldval' + algo_lib.keyval('kind', lib_x2cli_gen.Fieldkind_Print(val.kind.value)) + \
        algo_lib.keyval('absent', lib_x2cli_gen.Absent_Print(val.absent.value)) + \
        algo_lib.keyval('i', val.i) + algo_lib.keyval('d', algo_lib.double(val.d)) + \
        algo_lib.keyval('str', val.str)


def _find_header(hdr, name):
    """The value of the header named NAME in HDR, a canonical header block of
    repeated u16 name-len, name, u32 value-len and value, or None.  Names
    compare without regard to ASCII case, and a repeated name reads as its
    first."""
    pos = 0
    while len(hdr) - pos >= 2:
        nl = struct.unpack_from('<H', hdr, pos)[0]
        if len(hdr) - pos < 2 + nl + 4:
            break
        hname = bytes(hdr[pos + 2:pos + 2 + nl])
        vl = struct.unpack_from('<I', hdr, pos + 2 + nl)[0]
        if len(hdr) - pos < 2 + nl + 4 + vl:
            break
        if hname.lower() == name.encode().lower():
            return bytes(hdr[pos + 2 + nl + 4:pos + 2 + nl + 4 + vl])
        pos += 2 + nl + 4 + vl
    return None


class Schema:
    """Loads the openacr layouts of the app messages an app reads, from
    /sys/schema, and reads their fields (field).  Hand it every event of the
    client (handle), and act on the events it returns.  Its requests take ids
    from the client's rid(), as the app's do.  CLOCK reads the time in seconds;
    the loader asks again for a schema that settled unknown with no answer, when
    a record that arrived after it settled names it a second or more after it
    settled."""

    def __init__(self, clock=time.monotonic):
        self._clock = clock
        # most unknown entries that no parked record pins, plus those the parked records name,
        # and most key queries outstanding (FDb.max_schema_miss); the app sets it before it
        # hands the loader events
        self.max_schema_miss = 1024
        self.n_schema_ask_full = 0   # trace: a schema to ask for found the table full
        self.n_schema_evict = 0      # trace: an unknown entry deleted past max_schema_miss
        self._unknown = {}           # sid -> entry, settled unknown, oldest first (zd_schema_unknown)
        self._park_room = collections.deque()  # parks that wait for room (zd_park_room)
        self._open_rid = None
        self._sid = None
        self._refused = False
        self._entries = {}
        self._asks = []
        self._ask_by = {}
        self._parks = {}
        self._out = []

    def _find(self, sid, apptype):
        """The entry of schema SID, made unasked when no record named it before
        (lib_x2cli's SchemaFind).  APPTYPE, when not 0, makes it the record of
        that cluster type number."""
        e = self._entries.get(sid)
        if e is None:
            e = _Entry(sid, apptype)
            self._entries[sid] = e
        return e

    def _schema_full(self):
        """Whether max_schema_miss key queries are out or queued, so that a
        schema to ask for waits for room.  A refused /sys/schema asks nothing
        and a max_schema_miss of 0 frees no room, so neither waits (lib_x2cli's
        SchemaFullQ)."""
        n = len(self._asks) + len(self._ask_by)
        return not self._refused and n > 0 and n >= self.max_schema_miss

    def _stale(self, e, since):
        """Whether entry E, unknown, settled so long ago for a record that arrived
        at SINCE that a walk of the record asks for it again: it settled before
        SINCE, and a second ago or more (lib_x2cli's StaleQ).  A schema that
        settled while the record waited is the answer to the record's own query,
        so each schema is asked again at most once for a record, and its walk
        ends."""
        return e.state == _UNKNOWN and e.unknown_at < since and self._clock() >= e.unknown_at + 1.0

    def _unknown_list(self, e):
        """Put E, unknown, on the list of unknown entries unless a parked event
        pins it, and delete the oldest past max_schema_miss.  An entry the last
        walk of a parked event named stays off the list, so a record that names
        more unknown schemas than max_schema_miss keeps them all until it goes
        out.  An entry that settles stays off the list too, since _settle reads
        it after the delivery.  The caller holds E: it stays, so a
        max_schema_miss of 0 keeps one unknown entry (lib_x2cli's
        SchemaUnknownList)."""
        self._unknown.pop(e.sid, None)
        if e.pins == 0 and not e.settling:
            self._unknown[e.sid] = e
        while len(self._unknown) > self.max_schema_miss:
            oldest = next(iter(self._unknown))
            if oldest == e.sid:
                break
            self.n_schema_evict += 1
            del self._unknown[oldest]
            del self._entries[oldest]

    def _unknown_keep(self, e):
        """Keep E, just settled unknown, and stamp the time (lib_x2cli's
        SchemaUnknownKeep)."""
        e.unknown_at = self._clock()
        self._unknown_list(e)

    def _pin(self, held, e):
        """Pin E for HELD, whose walk names it, so it is not forgotten while
        HELD waits (lib_x2cli's SchemaPin).  A pinned entry is never on the list of
        unknown entries, so the first pin takes E off it."""
        held.pins.append(e)
        e.pins += 1
        if e.pins == 1:
            self._unknown.pop(e.sid, None)

    def _unpin(self, held, n):
        """Drop the N oldest pins of HELD, those of a walk before the last.  An
        unknown entry no parked event pins any more goes back on the list of
        unknown entries (lib_x2cli's ParkedUnpin)."""
        for e in held.pins[:n]:
            e.pins -= 1
            if e.pins == 0 and e.state == _UNKNOWN:
                self._unknown_list(e)
        del held.pins[:n]

    def _ask(self, c, e):
        """Ask /sys/schema for entry E now, or settle it unknown when the
        gateway refused the loader /sys/schema or max_schema_miss queries are
        already out, which _get and _miss let happen only while
        max_schema_miss is 0 (lib_x2cli's SchemaAsk)."""
        full = len(self._asks) + len(self._ask_by) >= self.max_schema_miss
        self._unknown.pop(e.sid, None)
        e.state = _UNKNOWN if self._refused or full else _ASK
        e.answered = False
        if e.state == _ASK:
            self._asks.append(e)
            self._ask_drain(c)
        else:
            self._unknown_keep(e)

    def _get(self, c, sid, apptype, room, since):
        """The entry of schema SID, made when no record named it before and
        asked for at once (lib_x2cli's SchemaGet).  An entry that settled
        unknown with no answer (its query was not sent or failed) is asked for
        again when a record that arrived at SINCE names it (_stale), unless
        /sys/schema was refused; one the gateway answered unknown stays so.  A
        schema to ask for while the table is full returns None and sets ROOM[0],
        a one-element list, and gets no entry.  APPTYPE is as for _find."""
        e = self._entries.get(sid)
        again = e is not None and not e.answered and not self._refused and self._stale(e, since)
        ask = e is None or again
        wait = ask and self._schema_full()
        self.n_schema_ask_full += wait
        room[0] = room[0] or wait
        if wait:
            return None
        e = self._find(sid, apptype)
        if ask:
            self._ask(c, e)
        return e

    def _ask_drain(self, c):
        """Send the key query of every schema waiting to be asked for, once
        /sys/schema is open (lib_x2cli's SchemaAskDrain)."""
        while self._sid is not None and self._asks:
            e = self._asks.pop(0)
            e.rid = c.rid()
            e.state = _ASKED
            self._ask_by[e.rid] = e
            key = lib_x2prot.get_appmsg_key(e.apptype) if e.apptype else lib_x2prot.schema_id_text(e.sid)
            k = x2_gen.Key(key=key.encode())
            kbuf = bytearray(k.size())
            k.encode_into(kbuf)
            c.send(x2_gen.UGQueryKeyMsg(request_id=c.request_id(e.rid), stream_id=x2_gen.StreamId(self._sid),
                                        key=bytes(kbuf)))

    def _settle(self, c, e, state, answered):
        """Settle entry E in STATE, and hand on every park that waited for it
        (lib_x2cli's SchemaSettle).  ANSWERED says the gateway answered; a failed
        or unsent query settles unknown with no answer.  While the parks go
        on, E is settling and stays off the list of unknown entries, so no
        eviction in the delivery deletes it."""
        e.state = state
        e.answered = answered
        if state == _UNKNOWN:
            e.unknown_at = self._clock()
        self._unknown.pop(e.sid, None)
        if e.rid is not None:
            self._ask_by.pop(e.rid, None)
            e.rid = None
        if e in self._asks:
            self._asks.remove(e)
        waiting, e.waiting = e.waiting, []
        e.settling = True
        for p in waiting:
            p.wait = None
            self._deliver(c, p)
        e.settling = False
        if state == _UNKNOWN:
            self._unknown_keep(e)
        self._room_drain(c)

    def _room_drain(self, c):
        """Deliver the parks that wait for room, oldest first, while fewer than
        max_schema_miss key queries are out or queued; a park whose event still
        finds no room waits again (lib_x2cli's SchemaRoomDrain)."""
        while self._park_room and not self._schema_full():
            self._deliver(c, self._park_room.popleft())

    def _missed(self, c, sid, answered):
        """Settle schema SID unknown when it is still asked for: a key query that
        found nothing (ANSWERED), or failed (lib_x2cli's SchemaMissed).  An id
        /sys/schema does not hold now it never will, so an answered id is not
        asked for again; a failed query leaves it not answered, and _get asks
        again for a record that arrives later (_stale)."""
        e = self._entries.get(sid)
        if e is not None and not e.settled():
            self._settle(c, e, _UNKNOWN, answered)

    def _miss(self, c, txn, room, held, since):
        """The first schema the messages of the Txnmsg frame TXN need that has
        not settled, or None (lib_x2cli's SchemaMiss).  A schema that waits for
        room sets ROOM[0] and is none.  An app's message waits
        for the record of its cluster type number, then for the layout the
        record names.  A number is known to its app once its record is acked,
        but a key query can reach a committer that does not hold the record
        yet, so a number that settled unknown is asked again by a later record
        that arrived after it settled (_stale).  HELD, when not
        None, is the parked event the walk is of: it pins every entry the walk
        gets, so none is forgotten before the record goes out (lib_x2cli's
        SchemaPinMaybe).  SINCE is when the record arrived."""
        t = _decode(x2_gen.Txnmsg, txn)
        ret = None
        for msg in _frames(t.payload) if t is not None else ():
            apptype = c.appmsg_cluster_type(msg)
            if apptype:
                record = self._get(c, lib_x2prot.get_appmsg_schema_id(apptype), apptype, room, since)
                self._pin_maybe(held, record)
                again = record is not None and self._stale(record, since)
                full = again and self._schema_full()
                room[0] = room[0] or full
                if again and not full:
                    self._ask(c, record)
                known = record is not None and record.state == _KNOWN
                layout = self._get(c, record.layout_id, 0, room, since) if known else None
                self._pin_maybe(held, layout)
                if record is not None and not record.settled():
                    miss = record
                elif layout is not None and not layout.settled():
                    miss = layout
                else:
                    miss = None
                ret = ret or miss
        return ret

    def _pin_maybe(self, held, e):
        """Pin E for HELD when both are set (lib_x2cli's SchemaPinMaybe)."""
        if held is not None and e is not None:
            self._pin(held, e)

    def _parked_miss(self, c, e, room, held, since):
        """The first schema that event E needs and that has not settled, or None
        (lib_x2cli's ParkedMiss).  ROOM, HELD and SINCE are as for _miss."""
        ret = None
        if isinstance(e, ev.Records):
            ret = self._miss(c, e.txn, room, held, since)
        elif isinstance(e, ev.GwMsg):
            answer = _decode(x2_gen.GUQueryRecMsg, e.msg)
            for rec in _frames(answer.rec) if answer is not None else ():
                m = self._miss(c, rec, room, held, since) if _HDR.unpack_from(rec)[0] == x2_gen.Txnmsg.TYPE else None
                ret = ret or m
        return ret

    def _park_hold(self, p, miss):
        """Make park P wait for MISS, delivered when that schema settles, or
        with MISS None for room, delivered when a key query settles
        (lib_x2cli's ParkHold)."""
        p.wait = miss
        if miss is not None:
            miss.waiting.append(p)
        else:
            self._park_room.append(p)

    def _park(self, key, e, miss, room, arrived):
        """Put event E of request KEY, which came at ARRIVED, behind the events
        held for KEY, making a park that waits for MISS, or for room when ROOM[0]
        is set, when none holds any, and return whether it did (lib_x2cli's
        ParkMsg)."""
        p = self._parks.get(key)
        if p is None and (miss is not None or room[0]):
            p = _Park(key, miss)
            self._park_hold(p, miss)
            self._parks[key] = p
        if p is not None:
            p.events.append(_Held(e, arrived))
        return p is not None

    def _deliver(self, c, p):
        """Hand on the events of park P in order, up to the first that needs a
        schema still missing or waits for room (lib_x2cli's ParkDeliver).  The
        walk of an event pins the entries it names before it unpins those of the
        walk before."""
        while p.events:
            room = [False]
            held = p.events[0]
            nold = len(held.pins)
            miss = self._parked_miss(c, held.event, room, held, held.arrived)
            self._unpin(held, nold)   # after the walk, so an entry both walks name is never unpinned between
            if miss is not None or room[0]:
                self._park_hold(p, miss)
                return
            self._unpin(held, len(held.pins))
            self._out.append(p.events.pop(0).event)
        self._parks.pop(p.key, None)

    def _learn_appmsg(self, c, apptype, keyed):
        """Learn KEYED, the /sys/schema record of the type number APPTYPE
        (lib_x2cli's AppmsgLearn).  The record settles the number known, even
        one that settled unknown before, or unknown when it names another
        number or no row.  The loader learns only the answers to its own key
        queries, so the number's entry exists; it is found, never asked for."""
        ssim = None if keyed.flags.del_ else _decode(x2_gen.SsimMsg, keyed.payload)
        tup = algo_lib.Tuple.read(bytes(ssim.data).decode('utf-8', 'replace')) if ssim else algo_lib.Tuple()
        layout = algo_lib.read_uuid(tup.get('appmsg'))
        record = self._find(lib_x2prot.get_appmsg_schema_id(apptype), apptype)
        read = tup.head == 'x2db.appmsg' and layout is not None and \
            lib_x2prot.read_appmsg_type(tup.get('type')) == apptype
        if read:
            record.layout_id = layout
        self._settle(c, record, _KNOWN if read else _UNKNOWN, True)

    def _learn_schema(self, c, sid, msg):
        """Learn MSG, the schema /sys/schema holds under key SID (SchemaLearn).
        A schema whose key is not the id of its own text settles unknown."""
        e = self._entries.get(sid)
        if e is None or e.settled():
            return
        badid = lib_x2prot.get_schema_id(msg.kind.value, bytes(msg.name), bytes(msg.text)) != sid
        if not badid and msg.kind.value == x2_gen.Schemakind_openacr:
            self._layout_load(e, bytes(msg.name).decode('utf-8', 'replace'), bytes(msg.text).decode('utf-8', 'replace'))
        self._settle(c, e, _UNKNOWN if badid else _KNOWN, True)

    @staticmethod
    def _layout_load(e, name, text):
        """Load the openacr layout TEXT of ctype NAME into entry E (LayoutLoad).
        A text that does not parse leaves E with no layout."""
        msg, why = lib_x2prot.openacr_msg_maybe(name, text)
        fields = []
        for i, line in enumerate(text.split('\n')):
            if why or i == 0 or not line:
                continue
            row = lib_x2prot.read_msgfield(line)
            if row is None:
                why = 'a row after the first is no gendb.msgfield row'
            elif row.msg() != msg.ctype:
                why = 'the row of %s lays out another ctype than %s' % (row.msgfield, msg.ctype)
            else:
                fields.append(row)
        if not why:
            e.msg = msg
            e.fields = fields

    def _learn_answer(self, c, answer):
        """Learn each record of ANSWER, an answer to a key query of the
        loader's: each keyed x2.SchemaMsg settles its id, a record of a type
        number settles the number, and a miss or a tombstone settles its key
        unknown."""
        for rec in _frames(answer.rec):
            keyeds = []
            t = _decode(x2_gen.Txnmsg, rec)
            if t is not None:
                keyeds = _frames(t.payload)
            elif _HDR.unpack_from(rec)[0] == x2_gen.KeyedMsg.TYPE:
                keyeds = [rec]
            for k in keyeds:
                keyed = _decode(x2_gen.KeyedMsg, k)
                if keyed is None:
                    continue
                key = bytes(keyed.key).decode('utf-8', 'replace')
                apptype = lib_x2prot.appmsg_key_maybe(key)
                sid = algo_lib.read_uuid(key)
                schema = None if keyed.flags.del_ else _decode(x2_gen.SchemaMsg, keyed.payload)
                if apptype is not None:
                    self._learn_appmsg(c, apptype, keyed)
                elif sid is not None and schema is not None:
                    self._learn_schema(c, sid, schema)
                elif sid is not None:
                    self._missed(c, sid, True)

    def handle(self, c, e):
        """Take event E of client C, and return the events the app acts on, in
        order.  The loader's own events -- the open of /sys/schema, its key
        queries and their answers -- return none.  A fetched record, or a query
        answer, that needs a schema not settled yet is held back with every later
        event of its request, and the events a settled schema releases return
        with the event that settled it.  The first login opens /sys/schema for
        read; the x2cli library opens it again after a lost connection."""
        self._out = []
        kind = e.kind
        if kind == 'authok':
            if self._open_rid is None:
                self._open_rid = c.rid()
                c.open(self._open_rid, '/sys/schema', 'read')
            self._out.append(e)
        elif kind == 'opened' and e.rid == self._open_rid:
            self._sid = e.sid
            self._ask_drain(c)
        elif kind == 'openend' and e.rid == self._open_rid:
            pass
        elif kind == 'disconnected':
            # a key query out on the lost connection is answered nowhere, so it
            # is asked again once /sys/schema opens again
            for a in list(self._ask_by.values()):
                a.rid = None
                a.state = _ASK
                self._asks.append(a)
            self._ask_by.clear()
            self._sid = None
            self._out.append(e)
        elif kind == 'gwerror' and self._open_rid is not None and e.rid == self._open_rid:
            self._refused = True
            for a in self._asks + list(self._ask_by.values()):
                self._missed(c, a.sid, False)
        elif kind == 'gwerror' and e.rid in self._ask_by:
            self._missed(c, self._ask_by[e.rid].sid, False)
        elif kind == 'gwmsg':
            self._gw_msg(c, e)
        elif kind == 'records':
            room = [False]
            now = self._clock()
            miss = self._miss(c, e.txn, room, None, now)
            if not self._park(e.rid, e, miss, room, now):
                self._out.append(e)
        elif kind in ('fetchend', 'gap'):
            if not self._park(e.rid, e, None, [False], self._clock()):
                self._out.append(e)
        else:
            self._out.append(e)
        return self._out

    def _gw_msg(self, c, e):
        """Take the gateway message E.  An answer to a key query of the loader's
        is the loader's, and so is its end, which settles a schema still asked
        unknown.  An answer to the app's query is held back while one of its
        records needs a schema, and its end behind it (SchemaQueryEnd)."""
        answer = _decode(x2_gen.GUQueryRecMsg, e.msg)
        end = _decode(x2_gen.GUEndRequestMsg, e.msg)
        rid = (answer or end).request_id.value if (answer or end) is not None else None
        if rid in self._ask_by and answer is not None:
            self._learn_answer(c, answer)
        elif rid in self._ask_by:
            self._missed(c, self._ask_by[rid].sid, True)
        elif answer is not None or end is not None:
            room = [False]
            now = self._clock()
            miss = self._parked_miss(c, e, room, None, now) if answer is not None else None
            if not self._park(rid, e, miss, room, now):
                self._out.append(e)
        else:
            self._out.append(e)

    def _openacr_field(self, body, msgtype, layout, path):
        """Read the field at PATH of BODY, an app's openacr message whose type
        number on the cluster is MSGTYPE, by the entry LAYOUT, None when the
        loader holds none (lib_x2cli's OpenacrField)."""
        if layout is None or layout.msg is None:
            return _absent(lib_x2cli_gen.Absent_unparsed)
        row = next((f for f in layout.fields if f.name() == path), None)
        if row is None:
            return _absent(lib_x2cli_gen.Absent_missing)
        # the reads check the header's type against the field's, and a record
        # reaches the app under the app's own number
        msg = bytearray(body)
        struct.pack_into('<I', msg, 0, msgtype)
        fld = lib_x2prot.openacr_field_fill(row, msgtype)
        ln = min(_HDR.unpack_from(msg)[1], len(msg))
        fixed = fld.fldtype.value == algo_gen.Fldtype_fixed
        inside = fld.offset >= 0 and fld.width >= 0 and fld.offset + fld.width <= ln
        at = bytes(msg[fld.offset:fld.offset + fld.width]) if inside else None
        unparsed = _absent(lib_x2cli_gen.Absent_unparsed)
        kind = lib_x2cli_gen.Fieldkind
        if lib_x2prot.indexfld_int_q(fld):
            v = lib_x2prot.indexfld_id_maybe(fld, msg)
            # Fieldval.i is an i64, so an unsigned value from 2^63 up reads
            # negative, as C++ casts it
            i = v - (1 << 64) if v is not None and v >= 1 << 63 else v
            return unparsed if v is None else lib_x2cli_gen.Fieldval(kind=kind(lib_x2cli_gen.Fieldkind_int_), i=i)
        if fixed and fld.arg in ('i8', 'i16', 'i32', 'i64') and 1 <= fld.width <= 8:
            if at is None:
                return unparsed
            return lib_x2cli_gen.Fieldval(kind=kind(lib_x2cli_gen.Fieldkind_int_), i=int.from_bytes(at, 'little', signed=True))
        if fixed and fld.arg == 'bool' and fld.width == 1:
            if at is None:
                return unparsed
            return lib_x2cli_gen.Fieldval(kind=kind(lib_x2cli_gen.Fieldkind_bool_), i=1 if at[0] else 0)
        if fixed and fld.arg in ('f32', 'float', 'f64', 'double') and fld.width in (4, 8):
            if at is None:
                return unparsed
            d = struct.unpack('<f' if fld.width == 4 else '<d', at)[0]
            return lib_x2cli_gen.Fieldval(kind=kind(lib_x2cli_gen.Fieldkind_float_), d=d)
        if lib_x2prot.indexfld_bytes_q(fld):
            key = lib_x2prot.indexfld_key_maybe(fld, msg)
            return unparsed if key is None else _string(key)
        return _absent(lib_x2cli_gen.Absent_mismatch)

    def _find_field(self, c, msg, path):
        """Read PATH out of MSG on client C, looking through every wrapper on the
        way (lib_x2cli's FindField).  MSG is a memoryview; each wrapper's payload
        is a view of it, so a walk of nested wrappers copies no byte and costs
        time linear in the record.  Each layer keeps its bounds checks: a frame
        outside its wrapper's payload does not frame."""
        attr = path.startswith('@')
        name = path[1:]
        while True:
            if len(msg) < 8:
                return _absent(lib_x2cli_gen.Absent_missing)
            typ = _HDR.unpack_from(msg)[0]
            keyed = _decode(x2_gen.KeyedMsg, msg)
            headers = _decode(x2_gen.HeadersMsg, msg)
            dated = _decode(x2_gen.EventTimeMsg, msg)
            if typ in (x2_gen.KeyedMsg.TYPE, x2_gen.HeadersMsg.TYPE, x2_gen.EventTimeMsg.TYPE) \
                    and keyed is None and headers is None and dated is None:
                return _absent(lib_x2cli_gen.Absent_unparsed)
            if keyed is not None and attr and name == 'key':
                return _string(keyed.key)
            if headers is not None and attr:
                value = _find_header(headers.hdr, name)
                if value is not None:
                    return _string(value)
            wrapper = keyed or headers or dated
            if wrapper is not None:
                inner = _first_frame(wrapper.payload)
                if inner is None:
                    return _absent(lib_x2cli_gen.Absent_missing)
                msg = inner
                continue
            if attr:
                return _absent(lib_x2cli_gen.Absent_missing)
            text = _decode(x2_gen.RawMsg, msg) or _decode(x2_gen.TextMsg, msg)
            if text is not None:
                return _string(text.data) if path == '' else _absent(lib_x2cli_gen.Absent_missing)
            apptype = c.appmsg_cluster_type(msg)
            if apptype:
                # an app's message: its type number names a record on
                # /sys/schema, and the record names the layout
                record = self._entries.get(lib_x2prot.get_appmsg_schema_id(apptype))
                layout = self._entries.get(record.layout_id) if record is not None and record.state == _KNOWN else None
                return self._openacr_field(msg, apptype, layout, path)
            # a JSON, Avro or protobuf body is not decoded here, and every
            # other message is no payload format a field read reads
            return _absent(lib_x2cli_gen.Absent_unparsed)

    def field(self, c, msg, path, want=lib_x2cli_gen.Fieldkind_any):
        """The field at PATH of MSG, the bytes of a message the app read on
        client C, a payload or a wrapper around one, as a lib_x2cli_gen.Fieldval,
        with the value as WANT, a lib_x2cli_gen.Fieldkind_ value, asks for it
        (lib_x2cli's FieldGet).  A field reads as absent, with the reason, when
        no field is at the path, when its value is of another type or is no
        scalar, and when the payload does not decode."""
        ret = self._find_field(c, memoryview(bytes(msg)), path)
        if ret.absent.value == lib_x2cli_gen.Absent_none and want != lib_x2cli_gen.Fieldkind_any \
                and ret.kind.value != want:
            ret = _absent(lib_x2cli_gen.Absent_mismatch)
        return ret
