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
# Source: py/test/test_schema.py
#

"""The schema loader x2.Schema, driven by constructed events with no socket, by
the rules of lib_x2cli's schema.cpp and field.cpp.  The conformance comptests
atf_x2cli.Appmsg and atf_x2cli.AppmsgField check the same loader against a
cluster."""

import struct
import unittest

import lib_x2prot
from gen import ams_gen, lib_x2cli_gen, x2_gen

import x2
from x2 import events as ev

from test.test_appmsg import ORDER, ORDER_ID, cmds, output
from test.test_x2cli import Cli, frame

# the cluster's number of the order layout, as the office gives it
ORDER_TYPE = 0x80000005
# a layout with one u64 field, and the cluster's number of it
WIDE = ('gendb.msg  ctype:ams.WideMsg  payloadhdr:ams.MsgHeader  type:2005  len:16  comment:""\n'
        'gendb.msgfield  msgfield:ams.WideMsg/id  fldtype:fixed  arg:u64  offset:8  width:8  aux:0\n')
WIDE_TYPE = 0x80000006
SCHEMA_SID = 77


class FakeClient:
    """The calls of x2.Client that x2.Schema makes, kept for the test to read.
    A type number is looked up in CLI, a real x2cli library."""

    def __init__(self, cli):
        self.cli = cli
        self.next = 1
        self.sent = []
        self.opens = []

    def rid(self):
        ret = self.next
        self.next += 1
        return ret

    def request_id(self, rid):
        return x2_gen.RequestId(proc_id=ams_gen.ProcId(7), value=rid)

    def send(self, msg):
        self.sent.append(msg)

    def open(self, rid, name, mode='read'):
        self.opens.append((rid, name, mode))

    def appmsg_cluster_type(self, msg):
        return self.cli.appmsg_cluster_type(msg)

    def asks(self):
        """The key queries sent so far, as (request id, key text), and forget
        them."""
        ret = [(q.request_id.value, bytes(x2_gen.Key.decode(bytes(q.key)).key).decode()) for q in self.sent]
        self.sent = []
        return ret


def registered():
    """An x2cli library that registered the order layout, logged in and heard
    that the office gave it ORDER_TYPE."""
    c = Cli()
    c.cli.start()
    c.cli.appmsg_register(ORDER.encode())
    ask = cmds(c.login())[0].request_id
    c.cli.frame(output(ask, 'stdout', 'x2db.appmsg  appmsg:%s  type:%d' % (ORDER_ID, ORDER_TYPE)))
    c.take()
    return c.cli


def order(qty=100, price=-5, length=33, typ=2004):
    """An order of type TYP whose header says LENGTH: ioc 1, QTY, PRICE, symbol
    AB padded with NUL, user 9."""
    body = struct.pack('<IIBiq8sI', typ, length, 1, qty, price, b'AB', 9)
    return body[:max(length, 8)]


def txn(*payloads):
    """The frame of one record holding PAYLOADS as its messages."""
    return frame(x2_gen.Txnmsg(nmsg=len(payloads), payload=b''.join(payloads)))


def keyed_answer(c, rid, key, payload, delete=False):
    """The frame of the answer to key query RID of client C: one record of
    /sys/schema holding PAYLOAD keyed by KEY, a tombstone when DELETE."""
    flags = x2_gen.KeyedFlags()
    flags.del_ = delete
    keyed = frame(x2_gen.KeyedMsg(flags=flags, key=key.encode(), payload=payload))
    return frame(x2_gen.GUQueryRecMsg(request_id=c.request_id(rid), rec=txn(keyed)))


def appmsg_row(apptype, layout_id):
    """The x2db.appmsg row of /sys/schema that gives APPTYPE the layout
    LAYOUT_ID, an SsimMsg frame."""
    text = 'x2db.appmsg  appmsg:%s  type:%d' % (layout_id, apptype)
    return frame(x2_gen.SsimMsg(data=text.encode()))


def layout_msg(name, text):
    """The SchemaMsg frame of the openacr layout TEXT of ctype NAME."""
    return frame(x2_gen.SchemaMsg(kind=x2_gen.Schemakind(x2_gen.Schemakind_openacr), name=name.encode(),
                                  text=text.encode()))


def layout_id(name, text):
    return lib_x2prot.schema_id_text(lib_x2prot.get_schema_id(x2_gen.Schemakind_openacr, name, text))


def gwmsg(msg):
    return ev.GwMsg(frame(msg))


class Clock:
    """A clock in seconds that the test moves."""

    def __init__(self):
        self.now = 100.0

    def __call__(self):
        return self.now


class TestSchema(unittest.TestCase):
    def login(self, cli=None, clock=None):
        """A loader and its client, logged in, with /sys/schema open.  CLOCK,
        when given, is the loader's clock."""
        s = x2.Schema(clock) if clock else x2.Schema()
        c = FakeClient(cli or registered())
        auth = ev.AuthOk('u', 'c', 0, 0)
        self.assertEqual(s.handle(c, auth), [auth])
        self.assertEqual(len(c.opens), 1)
        self.assertEqual(c.opens[0][1:], ('/sys/schema', 'read'))
        self.assertEqual(s.handle(c, ev.Opened(c.opens[0][0], SCHEMA_SID, 0, 0, 0, True, '/sys/schema')), [])
        return s, c

    def settle_order(self, s, c):
        """Answer the ask of the order's type number and then that of its
        layout, and return what the second answer released."""
        [(ask, key)] = c.asks()
        self.assertEqual(key, lib_x2prot.get_appmsg_key(ORDER_TYPE))
        self.assertEqual(s.handle(c, ev.GwMsg(keyed_answer(c, ask, key, appmsg_row(ORDER_TYPE, ORDER_ID)))), [])
        [(ask, key)] = c.asks()
        self.assertEqual(key, ORDER_ID)
        return s.handle(c, ev.GwMsg(keyed_answer(c, ask, key, layout_msg('ams.SampMengNewOrderReqMsg', ORDER))))

    def field(self, s, c, rec, path):
        """The field PATH of the first message of the record event REC, as
        (kind, absent, i, str)."""
        val = s.field(c, x2_gen.Txnmsg.decode(rec.txn).payload, path)
        return (val.kind.value, val.absent.value, val.i, val.str)

    def test_fetch_parks(self):
        """Fetch records whose layout the loader has not met, and check that
        they wait for it and then reach the app in order:
        1. Log in, and hand the loader a record of an order.  Check that it is
           held back and that one key query asks for appmsg/2147483653.
        2. Hand it a record of a text message and the fetch's end, and check
           that both are held behind the order.
        3. Answer the query with the x2db.appmsg row, and check that the three
           events stay held and that the next query asks for the layout's id.
        4. Answer with the layout, and check that the three events come out in
           the order they came, and that the order's qty reads 100."""
        s, c = self.login()
        rec1 = ev.Records(9, 0, txn(order()))
        self.assertEqual(s.handle(c, rec1), [])
        rec2 = ev.Records(9, 0, txn(frame(x2_gen.TextMsg(data=b'hi'))))
        end = ev.FetchEnd(9, 0, '')
        self.assertEqual(s.handle(c, rec2), [])
        self.assertEqual(s.handle(c, end), [])
        released = self.settle_order(s, c)
        self.assertEqual(released, [rec1, rec2, end])
        self.assertEqual(self.field(s, c, rec1, 'qty'), (lib_x2cli_gen.Fieldkind_int_, lib_x2cli_gen.Absent_none,
                                                         100, ''))

    def test_query_end_parks(self):
        """Answer the app's key query with a record whose layout the loader has
        not met, and check that the query's end waits behind the answer:
        1. Log in, and hand the loader the answer to query 20, a record of an
           order.  Check that it is held back.
        2. Hand it the end of query 20, and check that it is held too.
        3. Hand it the end of query 21, whose answer the loader holds none of,
           and check that it comes out at once.
        4. Settle the order's layout, and check that the answer and then the
           end of query 20 come out."""
        s, c = self.login()
        answer = gwmsg(x2_gen.GUQueryRecMsg(request_id=c.request_id(20), rec=txn(order())))
        self.assertEqual(s.handle(c, answer), [])
        end = gwmsg(x2_gen.GUEndRequestMsg(request_id=c.request_id(20)))
        self.assertEqual(s.handle(c, end), [])
        other = gwmsg(x2_gen.GUEndRequestMsg(request_id=c.request_id(21)))
        self.assertEqual(s.handle(c, other), [other])
        self.assertEqual(self.settle_order(s, c), [answer, end])

    def test_lost_asks_again(self):
        """Lose the connection while a key query is out, and check that the
        loader asks again once /sys/schema opens again:
        1. Log in, and hand the loader a record of an order, which sends one
           query.
        2. Lose the connection, and check that the app hears it.
        3. Log in again, and check that /sys/schema is not opened a second
           time and that no query goes out before it reopens.
        4. Reopen /sys/schema, and check that the query goes out again under a
           new id, for the same key.
        5. Settle the order's layout, and check that the record comes out."""
        s, c = self.login()
        rec = ev.Records(9, 0, txn(order()))
        self.assertEqual(s.handle(c, rec), [])
        [(first, _)] = c.asks()
        lost = ev.Disconnected()
        self.assertEqual(s.handle(c, lost), [lost])
        auth = ev.AuthOk('u', 'c', 0, 0)
        self.assertEqual(s.handle(c, auth), [auth])
        self.assertEqual(len(c.opens), 1)
        self.assertEqual(c.asks(), [])
        self.assertEqual(s.handle(c, ev.Opened(c.opens[0][0], SCHEMA_SID, 0, 0, 0, True, '/sys/schema',
                                               reopen=True)), [])
        self.assertEqual(len(c.sent), 1)
        second = c.sent[0].request_id.value
        self.assertNotEqual(second, first)
        self.assertEqual(self.settle_order(s, c), [rec])

    def test_open_refused(self):
        """Refuse the loader's open of /sys/schema, and check that every layout
        settles unknown:
        1. Log in, and hand the loader a record of an order before /sys/schema
           opens.  Check that it is held and no query goes out.
        2. Refuse the open, and check that the record comes out, and that its
           qty reads absent, unparsed.
        3. Hand it a record of another number, and check that it comes out at
           once with no query."""
        s = x2.Schema()
        c = FakeClient(registered())
        s.handle(c, ev.AuthOk('u', 'c', 0, 0))
        rec = ev.Records(9, 0, txn(order()))
        self.assertEqual(s.handle(c, rec), [])
        self.assertEqual(c.sent, [])
        self.assertEqual(s.handle(c, ev.GwError(c.opens[0][0], None, 0, 'refused')), [rec])
        self.assertEqual(self.field(s, c, rec, 'qty')[1], lib_x2cli_gen.Absent_unparsed)
        rec2 = ev.Records(9, 0, txn(order(typ=WIDE_TYPE)))
        self.assertEqual(s.handle(c, rec2), [rec2])
        self.assertEqual(c.sent, [])

    def test_bad_schema_id(self):
        """Answer the ask of a layout with a layout whose text is not the one
        its key names, and check that the layout settles unknown:
        1. Log in, hand the loader a record of an order, and answer the ask of
           its number.
        2. Answer the ask of the layout with the order's text plus a comment
           line, under the order's id.
        3. Check that the record comes out, and that its qty reads absent,
           unparsed."""
        s, c = self.login()
        rec = ev.Records(9, 0, txn(order()))
        s.handle(c, rec)
        [(ask, key)] = c.asks()
        s.handle(c, ev.GwMsg(keyed_answer(c, ask, key, appmsg_row(ORDER_TYPE, ORDER_ID))))
        [(ask, key)] = c.asks()
        bad = layout_msg('ams.SampMengNewOrderReqMsg', ORDER.replace('qty', 'qtx'))
        self.assertEqual(s.handle(c, ev.GwMsg(keyed_answer(c, ask, key, bad))), [rec])
        self.assertEqual(self.field(s, c, rec, 'qty')[1], lib_x2cli_gen.Absent_unparsed)

    def test_bad_appmsg_record(self):
        """Answer the ask of a type number with records that do not give it a
        layout, and check that each settles the number unknown with no ask of a
        layout:
        1. Answer appmsg/2147483653 with an x2db.appmsg row of 2147483654.
        2. On a second loader, answer it with a tombstone.
        3. On a third loader, end the ask with no record.
        4. On each, check that the record comes out, that its qty reads
           absent, unparsed, and that no further query goes out."""
        for answer in ('other', 'tombstone', 'end'):
            s, c = self.login()
            rec = ev.Records(9, 0, txn(order()))
            s.handle(c, rec)
            [(ask, key)] = c.asks()
            if answer == 'other':
                msg = keyed_answer(c, ask, key, appmsg_row(ORDER_TYPE + 1, ORDER_ID))
            elif answer == 'tombstone':
                msg = keyed_answer(c, ask, key, b'', delete=True)
            else:
                msg = frame(x2_gen.GUEndRequestMsg(request_id=c.request_id(ask)))
            self.assertEqual(s.handle(c, ev.GwMsg(msg)), [rec], answer)
            self.assertEqual(self.field(s, c, rec, 'qty')[1], lib_x2cli_gen.Absent_unparsed, answer)
            self.assertEqual(c.asks(), [], answer)

    def test_fields(self):
        """Read every field of an order by name, and of an order cut short, and
        check that each reads as lib_x2cli reads it (atf_x2cli.AppmsgField):
        1. Settle the order's layout.
        2. Check that ioc reads bool 1, qty int 100, price int -5, symbol the
           string AB, user int 9, and side absent, missing.
        3. Check that qty read as a string is absent, mismatch.
        4. Cut the order's header length to 20, and check that qty, which ends
           at 13, still reads 100 and that price, which ends at 21, reads
           absent, unparsed."""
        s, c = self.login()
        rec = ev.Records(9, 0, txn(order()))
        s.handle(c, rec)
        self.settle_order(s, c)
        k, a = lib_x2cli_gen, lib_x2cli_gen.Absent_none
        self.assertEqual(self.field(s, c, rec, 'ioc'), (k.Fieldkind_bool_, a, 1, ''))
        self.assertEqual(self.field(s, c, rec, 'qty'), (k.Fieldkind_int_, a, 100, ''))
        self.assertEqual(self.field(s, c, rec, 'price'), (k.Fieldkind_int_, a, -5, ''))
        self.assertEqual(self.field(s, c, rec, 'symbol'), (k.Fieldkind_string, a, 0, 'AB'))
        self.assertEqual(self.field(s, c, rec, 'user'), (k.Fieldkind_int_, a, 9, ''))
        self.assertEqual(self.field(s, c, rec, 'side')[1], k.Absent_missing)
        self.assertEqual(s.field(c, order(), 'qty', k.Fieldkind_string).absent.value, k.Absent_mismatch)
        short = order(length=20)
        self.assertEqual(s.field(c, short, 'qty').i, 100)
        self.assertEqual(s.field(c, short, 'price').absent.value, k.Absent_unparsed)

    def test_u64_reads_signed(self):
        """Read a u64 field that holds 2^64-1, and check that it reads as the
        int -1, as lib_x2cli casts it (val.i = i64(id)):
        1. Hand the loader a record of a message of cluster type 2147483654
           whose u64 id holds 2^64-1.
        2. Settle the number with the wide layout, and the layout itself.
        3. Check that id reads int -1, and that 2^63-1 reads as itself."""
        s, c = self.login()
        wide_id = layout_id('ams.WideMsg', WIDE)
        msg = struct.pack('<IIQ', WIDE_TYPE, 16, (1 << 64) - 1)
        rec = ev.Records(9, 0, txn(msg))
        s.handle(c, rec)
        [(ask, key)] = c.asks()
        self.assertEqual(key, 'appmsg/%d' % WIDE_TYPE)
        s.handle(c, ev.GwMsg(keyed_answer(c, ask, key, appmsg_row(WIDE_TYPE, wide_id))))
        [(ask, key)] = c.asks()
        self.assertEqual(s.handle(c, ev.GwMsg(keyed_answer(c, ask, key, layout_msg('ams.WideMsg', WIDE)))), [rec])
        val = s.field(c, msg, 'id')
        self.assertEqual((val.kind.value, val.absent.value, val.i),
                         (lib_x2cli_gen.Fieldkind_int_, lib_x2cli_gen.Absent_none, -1))
        self.assertEqual(s.field(c, struct.pack('<IIQ', WIDE_TYPE, 16, (1 << 63) - 1), 'id').i, (1 << 63) - 1)

    def test_appmsg_reask(self):
        """Meet a type number that settled unknown, within its second and then
        after it, and check that only the later record asks again
        (lib_x2cli.AppmsgReask):
        1. Hand the loader a record of an order, and end the ask of its number
           with no record.  Check that the record comes out.
        2. Hand it a second record half a second later, and check that it comes
           out at once with no query.
        3. Hand it a third record a second after the miss, and check that it is
           held back and that one query asks for appmsg/2147483653 again.
        4. Answer it and the layout's query, and check that the third record
           comes out and that its qty reads 100.
        5. Check that a miss of the layout's id stays final: on a second loader,
           end the layout's query with no record, and hand it a record a second
           later, which comes out at once with no query."""
        clock = Clock()
        s, c = self.login(clock=clock)
        rec1 = ev.Records(9, 0, txn(order()))
        self.assertEqual(s.handle(c, rec1), [])
        [(ask, key)] = c.asks()
        self.assertEqual(s.handle(c, gwmsg(x2_gen.GUEndRequestMsg(request_id=c.request_id(ask)))), [rec1])
        clock.now += 0.5
        rec2 = ev.Records(9, 0, txn(order()))
        self.assertEqual(s.handle(c, rec2), [rec2])
        self.assertEqual(c.asks(), [])
        clock.now += 0.5
        rec3 = ev.Records(9, 0, txn(order()))
        self.assertEqual(s.handle(c, rec3), [])
        self.assertEqual(self.settle_order(s, c), [rec3])
        self.assertEqual(self.field(s, c, rec3, 'qty')[:3], (lib_x2cli_gen.Fieldkind_int_, lib_x2cli_gen.Absent_none,
                                                             100))
        clock = Clock()
        s, c = self.login(clock=clock)
        rec = ev.Records(9, 0, txn(order()))
        s.handle(c, rec)
        [(ask, key)] = c.asks()
        s.handle(c, ev.GwMsg(keyed_answer(c, ask, key, appmsg_row(ORDER_TYPE, ORDER_ID))))
        [(ask, key)] = c.asks()
        self.assertEqual(s.handle(c, gwmsg(x2_gen.GUEndRequestMsg(request_id=c.request_id(ask)))), [rec])
        clock.now += 2
        rec2 = ev.Records(9, 0, txn(order()))
        self.assertEqual(s.handle(c, rec2), [rec2])
        self.assertEqual(c.asks(), [])

    def test_schema_cap(self):
        """Feed records that name more fresh schemas than max_schema_miss, and
        check that the loader holds a bounded table and delivers every record
        in order once room frees (lib_x2cli's SchemaFullQ, SchemaUnknownKeep and
        SchemaRoomDrain):
        1. Log in with max_schema_miss 2, and hand the loader five records of
           five fresh type numbers.
        2. Check that two key queries are out, that the loader holds two
           entries, that no record is delivered, and that three asks found the
           table full.
        3. End each key query as it goes out with no record, which settles its
           number unknown.  After each end, check that at most two queries are
           out and at most two unknown entries are held.
        4. Check that the five records came out in the order they came, that
           the loader deleted three unknown entries, and that no query is out
           and no park waits."""
        s, c = self.login()
        s.max_schema_miss = 2
        recs = [ev.Records(30 + i, 0, txn(order(typ=0x80000010 + i))) for i in range(5)]
        for rec in recs:
            self.assertEqual(s.handle(c, rec), [])
        self.assertEqual(len(c.sent), 2)
        self.assertEqual(len(s._entries), 2)
        self.assertEqual(len(s._ask_by) + len(s._asks), 2)
        self.assertEqual(s.n_schema_ask_full, 3)
        out = []
        sent = 0
        while sent < len(c.sent):
            ask = c.sent[sent].request_id.value
            sent += 1
            out += s.handle(c, gwmsg(x2_gen.GUEndRequestMsg(request_id=c.request_id(ask))))
            self.assertLessEqual(len(s._ask_by) + len(s._asks), 2)
            self.assertLessEqual(len(s._unknown), 2)
            self.assertLessEqual(len(s._entries), 4)
        self.assertEqual(out, recs)
        self.assertEqual(sent, 5)
        self.assertEqual(s.n_schema_evict, 3)
        self.assertEqual((len(s._ask_by), len(s._asks), len(s._parks), len(s._park_room)), (0, 0, 0, 0))

    def test_walk_resume(self):
        """Hand the loader a record that names more unknown schemas than max_schema_miss,
        and check that it reaches the app, and that a cap of 0 keeps the entry it returns
        (lib_x2cli.SchemaWalkResume):
        1. Log in with max_schema_miss 2, and hand the loader one record whose five
           messages are of five fresh type numbers.
        2. End the key query first in line with no record, until the record comes out,
           at most 20 times.
        3. Check that exactly 5 queries went out, that the record came out, and that
           the loader deleted 3 unknown entries.
        4. Set max_schema_miss to 0 and hand the loader a record of one fresh type
           number.  Check that the record comes out at once and that the entry is held
           unknown."""
        s, c = self.login()
        s.max_schema_miss = 2
        rec = ev.Records(30, 0, txn(*[order(typ=0x80000010 + i) for i in range(5)]))
        out = s.handle(c, rec)
        sent = 0
        while not out and sent < 20 and sent < len(c.sent):
            ask = c.sent[sent].request_id.value
            sent += 1
            out += s.handle(c, gwmsg(x2_gen.GUEndRequestMsg(request_id=c.request_id(ask))))
        self.assertEqual(len(c.sent), 5)
        self.assertEqual(out, [rec])
        self.assertEqual(s.n_schema_evict, 3)
        s, c = self.login()
        s.max_schema_miss = 0
        rec0 = ev.Records(31, 0, txn(order(typ=0x80000020)))
        self.assertEqual(s.handle(c, rec0), [rec0])
        self.assertEqual(len(s._unknown), 1)
        self.assertEqual(len(s._parks), 0)

    def test_walk_since(self):
        """Hand the loader a record of two type numbers, end the query of the first
        as unknown while the record waits, and check that the record does not ask
        for the first again, but a later record does (lib_x2cli.SchemaWalkResume,
        steps 5-7):
        1. Log in with max_schema_miss 2, and hand the loader a record of two fresh
           type numbers.  Check that two key queries went out.
        2. End the first query with no record, then date the record's arrival 3
           seconds back and the first entry's unknown state 2 seconds back.
        3. End the second query.  Check that the record comes out, that no query
           went out, and that the first entry is still unknown.
        4. Hand the loader a record of the first number.  Check that it is held
           back, and that one query asks for the first number again.
        5. End that query, and check that the record comes out."""
        clock = Clock()
        s, c = self.login(clock=clock)
        s.max_schema_miss = 2
        first, second = 0x80000030, 0x80000031
        rec = ev.Records(30, 0, txn(order(typ=first), order(typ=second)))
        self.assertEqual(s.handle(c, rec), [])
        [(ask1, key1), (ask2, key2)] = c.asks()
        self.assertEqual((key1, key2), (lib_x2prot.get_appmsg_key(first), lib_x2prot.get_appmsg_key(second)))
        self.assertEqual(s.handle(c, gwmsg(x2_gen.GUEndRequestMsg(request_id=c.request_id(ask1)))), [])
        for park in s._parks.values():
            park.events[0].arrived -= 3
        s._entries[lib_x2prot.get_appmsg_schema_id(first)].unknown_at -= 2
        self.assertEqual(s.handle(c, gwmsg(x2_gen.GUEndRequestMsg(request_id=c.request_id(ask2)))), [rec])
        self.assertEqual(c.asks(), [])
        self.assertEqual(s._entries[lib_x2prot.get_appmsg_schema_id(first)].state, 'unknown')
        rec2 = ev.Records(31, 0, txn(order(typ=first)))
        self.assertEqual(s.handle(c, rec2), [])
        [(ask3, key3)] = c.asks()
        self.assertEqual(key3, key1)
        self.assertEqual(s.handle(c, gwmsg(x2_gen.GUEndRequestMsg(request_id=c.request_id(ask3)))), [rec2])

    def test_layout_answered(self):
        """Settle a layout unknown by a gateway error or by an end, hand a later
        record that names it, and check that the loader asks again only after the
        error (lib_x2cli.SchemaGet: the again rule, FSchema.answered):
        1. Log in, hand the loader a record of an order, and answer the key query
           of the order's number with the row of its layout.  Check that the
           layout's key query goes out.
        2. Fail that query with a gateway error, or end it with no record.  Check
           that the record comes out.
        3. Date the layout's unknown state 2 seconds back, and hand the loader a
           record of an order.  Check that, after the error, it is held back and a
           key query asks for the layout again, and that, after the end, the record
           comes out and no query goes out."""
        for answered in (False, True):
            s, c = self.login()
            rec = ev.Records(40, 0, txn(order()))
            self.assertEqual(s.handle(c, rec), [])
            [(ask, key)] = c.asks()
            self.assertEqual(s.handle(c, ev.GwMsg(keyed_answer(c, ask, key, appmsg_row(ORDER_TYPE, ORDER_ID)))), [])
            [(ask, key)] = c.asks()
            self.assertEqual(key, ORDER_ID)
            if answered:
                out = s.handle(c, gwmsg(x2_gen.GUEndRequestMsg(request_id=c.request_id(ask))))
            else:
                out = s.handle(c, ev.GwError(ask, None, 0, 'timeout'))
            self.assertEqual(out, [rec])
            layout = next(e for e in s._entries.values() if not e.apptype)
            self.assertEqual((layout.state, layout.answered), ('unknown', answered))
            layout.unknown_at -= 2
            rec2 = ev.Records(41, 0, txn(order()))
            if answered:
                self.assertEqual(s.handle(c, rec2), [rec2])
                self.assertEqual(c.asks(), [])
            else:
                self.assertEqual(s.handle(c, rec2), [])
                [(ask2, key2)] = c.asks()
                self.assertEqual(key2, ORDER_ID)

    def test_nested_wrappers(self):
        """Read fields through 400 nested wrappers, and check the values
        (lib_x2cli's FindField walks them in place):
        1. Settle the order's layout.
        2. Wrap the order in 400 x2.EventTimeMsg and one x2.KeyedMsg of key K.
        3. Check that qty reads 100 and @key reads K.
        4. Cut the innermost wrapper's header length below its own size, and check
           that qty reads absent, unparsed."""
        s, c = self.login()
        s.handle(c, ev.Records(9, 0, txn(order())))
        self.settle_order(s, c)
        buf = order()
        for _ in range(400):
            buf = frame(x2_gen.EventTimeMsg(payload=buf))
        buf = frame(x2_gen.KeyedMsg(key=b'K', payload=buf))
        self.assertEqual(s.field(c, buf, 'qty').i, 100)
        self.assertEqual(s.field(c, buf, '@key').str, 'K')
        bad = bytearray(frame(x2_gen.EventTimeMsg(payload=order())))
        struct.pack_into('<I', bad, 4, 12)
        self.assertEqual(s.field(c, bytes(bad), 'qty').absent.value, lib_x2cli_gen.Absent_unparsed)

    def test_layout_rules(self):
        """Load layouts by the rules lib_x2cli's LayoutLoad applies, and check
        that a computed field loads and reads absent while a layout of no app's
        type reads unparsed:
        1. Settle a number with a layout that holds a computed field (cppfunc)
           at offset 0 and width 0 beside a u32 field.  Check that the u32 field
           reads and that the computed field reads absent, mismatch, as
           lib_x2cli reads it.
        2. Settle another number with a layout of type 0, and check that its
           u32 field reads absent, unparsed."""
        for typ, want in ((2007, (lib_x2cli_gen.Absent_none, 9)), (0, (lib_x2cli_gen.Absent_unparsed, 0))):
            text = ('gendb.msg  ctype:ams.CompMsg  payloadhdr:ams.MsgHeader  type:%d  len:12  comment:""\n'
                    'gendb.msgfield  msgfield:ams.CompMsg/MsgType  fldtype:cppfunc  arg:algo.strptr  '
                    'offset:0  width:0  aux:0\n'
                    'gendb.msgfield  msgfield:ams.CompMsg/user  fldtype:fixed  arg:u32  offset:8  width:4  '
                    'aux:0\n') % typ
            sid = layout_id('ams.CompMsg', text)
            s, c = self.login()
            msg = struct.pack('<III', WIDE_TYPE, 12, 9)
            rec = ev.Records(9, 0, txn(msg))
            s.handle(c, rec)
            [(ask, key)] = c.asks()
            s.handle(c, ev.GwMsg(keyed_answer(c, ask, key, appmsg_row(WIDE_TYPE, sid))))
            [(ask, key)] = c.asks()
            self.assertEqual(s.handle(c, ev.GwMsg(keyed_answer(c, ask, key, layout_msg('ams.CompMsg', text)))), [rec])
            val = s.field(c, msg, 'user')
            self.assertEqual((val.absent.value, val.i), want, typ)
            if typ:
                self.assertEqual(s.field(c, msg, 'MsgType').absent.value, lib_x2cli_gen.Absent_mismatch)


if __name__ == '__main__':
    unittest.main()
