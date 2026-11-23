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
# Source: py/test/test_appmsg.py
#

"""The app type numbers of the x2cli library, driven by gateway frames, and the
rules of lib_x2prot they rest on.  The conformance comptests atf_x2cli.Appmsg
and atf_x2cli.AppmsgField check the rest against lib_x2cli."""

import struct
import unittest

import algo_lib
import lib_x2prot
from gen import algo_gen, ams_gen, x2_gen, x2db_gen

import x2
from x2 import events as ev

from test.test_x2cli import Cli, frame, rid

# the canonical text of the layout of ams.SampMengNewOrderReqMsg, as the Python
# codec carries it, and the id the C++ x2write printed for the rows of the tree
ORDER = ams_gen.SampMengNewOrderReqMsg.OPENACR
ORDER_ID = '88a362a7-18a1-d740-702f-3a23d1de1f8c'
OTHER = 'gendb.msg  ctype:ams.OtherAppMsg  payloadhdr:ams.MsgHeader  type:2004  len:12  comment:""\n'


def cmds(out):
    """The commands among the outputs OUT that went to the gateway."""
    ret = []
    for o in out:
        if isinstance(o, bytes) and int.from_bytes(o[:4], 'little') == x2_gen.UGCmdMsg.TYPE:
            ret.append(x2_gen.UGCmdMsg.decode(o))
    return ret


def events(out, cls):
    """The events among OUT of the generated class CLS."""
    return [o for o in out if isinstance(o, cls)]


def output(request_id, logcat, text):
    """The frame of an output message of command REQUEST_ID on LOGCAT."""
    return frame(x2_gen.GUCmdOutputMsg(request_id=request_id, logcat=logcat.encode(), text=text.encode()))


def order(typ=2004):
    """The frame of a 12-byte message of type number TYP."""
    return struct.pack('<II', typ, 12) + b'\0\0\0\0'


class TestLibX2prot(unittest.TestCase):
    def test_schema_id_as_cpp(self):
        """Compute the id of the order layout, and check that it is the id the
        C++ x2write printed for the same rows, and that a uuid prints and reads
        back as algo::Uuid does."""
        sid = lib_x2prot.get_schema_id(x2_gen.Schemakind_openacr, 'ams.SampMengNewOrderReqMsg', ORDER)
        self.assertEqual(lib_x2prot.schema_id_text(sid), ORDER_ID)
        self.assertEqual(algo_lib.read_uuid(ORDER_ID), sid)
        self.assertEqual(algo_lib.read_uuid('-' + ORDER_ID.replace('-', '').upper()), sid)
        for bad in ('8-8a362a7-18a1-d740-702f-3a23d1de1f8c', ORDER_ID + '-', ORDER_ID[:-1], ''):
            self.assertIsNone(algo_lib.read_uuid(bad))

    def test_openacrfld_key(self):
        """Cut keys from an app's message of the cluster's range, as the C++
        unit test lib_x2prot.OpenacrfldKey does, and check that no read leaves
        the message:
        1. Build a 12-byte message of type x2db.Appmsg_type_first holding the
           u32 9 at offset 8.
        2. Check that a field at offset 8 reads 9 as an id and as an eight-byte
           key, and that a field of the app's number 2004 reads nothing.
        3. Cut the length short, and check that the field reads nothing.
        4. Give a string field of each format an offset two gigabytes before
           the message, and check that each reads nothing, and that
           openacr_field_maybe refuses it and passes the u32 at offset 8."""
        body = bytearray(struct.pack('<III', x2db_gen.Appmsg_type_first, 12, 9))
        fld = x2_gen.Indexfld(msgtype=x2db_gen.Appmsg_type_first, fldtype=algo_gen.Fldtype(algo_gen.Fldtype_fixed),
                              arg='u32', offset=8, width=4)
        self.assertEqual(lib_x2prot.indexfld_id_maybe(fld, body), 9)
        self.assertEqual(lib_x2prot.indexfld_key_maybe(fld, body), bytes(7) + b'\x09')
        fld.msgtype = 2004
        self.assertIsNone(lib_x2prot.indexfld_id_maybe(fld, body))
        fld.msgtype = x2db_gen.Appmsg_type_first
        struct.pack_into('<I', body, 4, 11)
        self.assertIsNone(lib_x2prot.indexfld_id_maybe(fld, body))
        struct.pack_into('<I', body, 4, 12)
        fld.arg, fld.offset, fld.width = 'char', -2000000000, 1
        for fmt in (algo_gen.Fldtype_rpascal, algo_gen.Fldtype_rightpad, algo_gen.Fldtype_leftpad,
                    algo_gen.Fldtype_fixed):
            fld.fldtype = algo_gen.Fldtype(fmt)
            self.assertIsNone(lib_x2prot.indexfld_key_maybe(fld, body))
        layout = lib_x2prot.read_msg('gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:2004  len:12')
        row = lib_x2prot.read_msgfield('gendb.msgfield  msgfield:ams.Order/name  fldtype:rpascal  arg:char  '
                                       'offset:-2000000000  width:1  aux:0')
        self.assertNotEqual(lib_x2prot.openacr_field_maybe(layout, row), '')
        row = lib_x2prot.read_msgfield('gendb.msgfield  msgfield:ams.Order/user  fldtype:fixed  arg:u32  '
                                       'offset:8  width:4  aux:0')
        self.assertEqual(lib_x2prot.openacr_field_maybe(layout, row), '')
        self.assertEqual((row.msg(), row.name()), ('ams.Order', 'user'))
        self.assertEqual(lib_x2prot.appmsg_key_maybe('appmsg/2147483648'), x2db_gen.Appmsg_type_first)
        for key in ('appmsg/', 'appmsg/01', 'appmsg/4294967296', ORDER_ID):
            self.assertIsNone(lib_x2prot.appmsg_key_maybe(key))
        self.assertEqual(lib_x2prot.read_appmsg_type('first'), x2db_gen.Appmsg_type_first)

    def test_openacr_layout(self):
        """Judge the rows of openacr layouts, as the C++ unit test
        lib_x2prot.OpenacrLayout does, and check that a computed field passes
        and a type of no app is refused:
        1. Judge a computed field (cppfunc) at offset 0 and width 0, which amc
           writes, and check that openacr_field_maybe passes it.
        2. Judge a layout of type 2004, and check that openacr_msg_maybe passes
           it.
        3. Judge layouts of type 0 and 2147483648, and check that each is
           refused with the C++ text."""
        layout = lib_x2prot.read_msg('gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:2004  len:12')
        row = lib_x2prot.read_msgfield('gendb.msgfield  msgfield:ams.Order/MsgType  fldtype:cppfunc  '
                                       'arg:algo.strptr  offset:0  width:0  aux:0')
        self.assertEqual(lib_x2prot.openacr_field_maybe(layout, row), '')
        head = 'gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:%d  len:12  comment:""\n'
        self.assertEqual(lib_x2prot.openacr_msg_maybe('ams.Order', head % 2004)[1], '')
        for typ in (0, x2db_gen.Appmsg_type_first):
            self.assertEqual(lib_x2prot.openacr_msg_maybe('ams.Order', head % typ)[1],
                             "ams.Order has type %d, and an app's own type lies between 1 and 2147483647, "
                             "below the cluster's range" % typ)


class TestAppmsg(unittest.TestCase):
    def ask(self, c):
        """Start C, register the order layout, log in, and return the ask."""
        c.cli.start()
        self.assertIsNone(c.cli.appmsg_register(ORDER.encode()))
        self.assertEqual(cmds(c.take()), [])
        sent = cmds(c.login())
        self.assertEqual(len(sent), 1)
        self.assertEqual(bytes(sent[0].payload), ('appmsg %s -create' % ORDER_ID).encode())
        return sent[0].request_id

    def test_settle(self):
        """Register a layout before the login, answer its ask, and check that
        the app hears it once:
        1. Register the order layout, and check that no command goes out until
           the login, which sends one appmsg -create of its id.
        2. Answer with the x2db.appmsg row the office prints for the first
           number, type:first, and check that one UAAppmsgMsg carries it.
        3. Answer the status line and the end, and check that neither reaches
           the app."""
        c = Cli()
        ask = self.ask(c)
        c.cli.frame(output(ask, 'stdout', 'x2db.appmsg  appmsg:%s  type:first  ctype:ams.SampMengNewOrderReqMsg' % ORDER_ID))
        got = events(c.take(), x2_gen.UAAppmsgMsg)
        self.assertEqual([(g.local_type, g.cluster_type, bytes(g.error)) for g in got],
                         [(2004, x2db_gen.Appmsg_type_first, b'')])
        c.cli.frame(output(ask, 'stdout', 'x2rest.Cmdstat  status:0  lines:1'))
        c.cli.frame(frame(x2_gen.GUEndRequestMsg(request_id=ask)))
        out = c.take()
        self.assertEqual(events(out, x2_gen.UAAppmsgMsg) + events(out, x2_gen.UAGwMsg), [])

    def test_login_asks_again(self):
        """Lose the connection while an ask is out, and check that the next
        login asks again under another id, and that an answer to the first ask
        reaches the app as a UAGwMsg:
        1. Register the order layout and log in.
        2. Lose the connection, and log in again; check that a second ask goes
           out under a new id.
        3. Answer the first ask, and check that it reaches the app as
           UAGwMsg."""
        c = Cli()
        first = self.ask(c)
        c.cli.lost()
        c.tick(1)
        second = cmds(c.login())
        self.assertEqual(len(second), 1)
        self.assertNotEqual(second[0].request_id.value, first.value)
        c.cli.frame(output(first, 'stderr', 'late'))
        out = c.take()
        self.assertEqual(len(events(out, x2_gen.UAGwMsg)), 1)
        self.assertEqual(events(out, x2_gen.UAAppmsgMsg), [])

    def test_refuse(self):
        """Refuse layouts, and check each refusal:
        1. Refuse the order layout on stderr twice and end the ask, and check
           that one UAAppmsgMsg carries the first line.
        2. Register a second layout of type 2004, and check that it is refused
           at once, naming the first, with no ask.
        3. On another client, end an ask with no output, and check that the end
           refuses it.
        4. Check that a text with no gendb.msg row is refused why 3."""
        c = Cli()
        ask = self.ask(c)
        c.cli.frame(output(ask, 'stderr', 'appmsg: no layout'))
        c.cli.frame(output(ask, 'stderr', 'a second line'))
        c.cli.frame(frame(x2_gen.GUEndRequestMsg(request_id=ask)))
        got = events(c.take(), x2_gen.UAAppmsgMsg)
        self.assertEqual([bytes(g.error) for g in got], [b'appmsg: no layout'])
        c.cli.appmsg_register(OTHER.encode())
        out = c.take()
        got = events(out, x2_gen.UAAppmsgMsg)
        self.assertEqual(len(got), 1)
        self.assertTrue(bytes(got[0].error).startswith(
            b'ams.SampMengNewOrderReqMsg registered type 2004 already, under layout '))
        self.assertEqual(cmds(out), [])
        c2 = Cli()
        ask = self.ask(c2)
        c2.cli.frame(frame(x2_gen.GUEndRequestMsg(request_id=ask)))
        got = events(c2.take(), x2_gen.UAAppmsgMsg)
        self.assertEqual([bytes(g.error) for g in got], [b'the office gave the layout no type number'])
        self.assertEqual(c2.cli.appmsg_register(b'no layout here').why, x2_gen.Refusal_why_unknown)

    def test_register_again(self):
        """Register a layout the office refused, register it again, and check
        that the second registration asks again and a library refusal does not:
        1. Register the order layout, log in, and end its ask with a stderr
           line, as the office's refusal.  Check that one UAAppmsgMsg carries
           it.
        2. Register the same text again, and check that one appmsg -create of
           the layout goes out under a new id.
        3. Answer it with the x2db.appmsg row, and check that a second
           UAAppmsgMsg carries the number and no refusal.
        4. Register a layout of type 0, then the same text again, and check
           that the second registration asks nothing and tells nothing."""
        c = Cli()
        ask = self.ask(c)
        c.cli.frame(output(ask, 'stderr', 'timed out: no ack for a type record'))
        c.cli.frame(frame(x2_gen.GUEndRequestMsg(request_id=ask)))
        got = events(c.take(), x2_gen.UAAppmsgMsg)
        self.assertEqual([bytes(g.error) for g in got], [b'timed out: no ack for a type record'])
        self.assertIsNone(c.cli.appmsg_register(ORDER.encode()))
        sent = cmds(c.take())
        self.assertEqual([bytes(s.payload) for s in sent], [('appmsg %s -create' % ORDER_ID).encode()])
        self.assertNotEqual(sent[0].request_id.value, ask.value)
        c.cli.frame(output(sent[0].request_id, 'stdout',
                           'x2db.appmsg  appmsg:%s  type:2147483653' % ORDER_ID))
        got = events(c.take(), x2_gen.UAAppmsgMsg)
        self.assertEqual([(g.cluster_type, bytes(g.error)) for g in got], [(0x80000005, b'')])
        zero = b'gendb.msg  ctype:ams.Zero  payloadhdr:ams.MsgHeader  type:0  len:8  comment:""\n'
        c.cli.appmsg_register(zero)
        self.assertEqual(len(events(c.take(), x2_gen.UAAppmsgMsg)), 1)
        c.cli.appmsg_register(zero)
        out = c.take()
        self.assertEqual((cmds(out), events(out, x2_gen.UAAppmsgMsg)), ([], []))

    def test_row_after_stderr(self):
        """Answer an ask with a stderr line from another office ahead of the
        writer's row, and check that the row settles the layout:
        1. Register the order layout and log in.
        2. Answer with a timeout of node 1's office on stderr, and check that
           the app hears nothing.
        3. Answer with the writer's x2db.appmsg row, and check that one
           UAAppmsgMsg carries the number and no refusal.
        4. End the ask, and check that the app hears nothing more."""
        c = Cli()
        ask = self.ask(c)
        c.cli.frame(output(ask, 'stderr', 'timed out: at x2txn-1-0 appmsg'))
        self.assertEqual(events(c.take(), x2_gen.UAAppmsgMsg), [])
        c.cli.frame(output(ask, 'stdout', 'x2db.appmsg  appmsg:%s  type:first  ctype:ams.SampMengNewOrderReqMsg' % ORDER_ID))
        got = events(c.take(), x2_gen.UAAppmsgMsg)
        self.assertEqual([(g.cluster_type, bytes(g.error)) for g in got], [(x2db_gen.Appmsg_type_first, b'')])
        c.cli.frame(frame(x2_gen.GUEndRequestMsg(request_id=ask)))
        self.assertEqual(events(c.take(), x2_gen.UAAppmsgMsg), [])

    def test_outside_type(self):
        """Register layouts whose type numbers lie outside the app's numbers,
        and check that each is refused at once with no ask:
        1. Register a layout of type 0 and one of type 0x80000000.
        2. Check that each is told once, refused with the range in its text,
           and that no command goes out after the login."""
        c = Cli()
        c.cli.start()
        c.cli.appmsg_register(b'gendb.msg  ctype:ams.Zero  payloadhdr:ams.MsgHeader  type:0  len:8  comment:""\n')
        c.cli.appmsg_register(b'gendb.msg  ctype:ams.High  payloadhdr:ams.MsgHeader  type:2147483648  len:8  comment:""\n')
        got = events(c.take(), x2_gen.UAAppmsgMsg)
        self.assertEqual([bytes(g.error) for g in got], [
            b"ams.Zero has type 0, outside the app's numbers 1 to 2147483647",
            b"ams.High has type 2147483648, outside the app's numbers 1 to 2147483647"])
        self.assertEqual(cmds(c.login()), [])

    def test_publish(self):
        """Publish messages of a registered layout, and check that the client
        refuses them until the layout settles and then sends them with the
        cluster's number, the message inside a keyed message too:
        1. Open a writer, and register the order layout.
        2. Publish an order, and check that it is refused why 9.
        3. Settle the layout with 0x80000005, publish the order and a keyed
           message wrapping one, and publish one with an ack.  Check that each
           goes out with 0x80000005 inside, and that the app's bytes keep 2004.
        4. Hand the client a record of the two sent messages, and check that the
           app reads them under 2004 again."""
        c = Cli()
        ask = self.ask(c)
        sid = c.writer(eof=0)
        self.assertEqual(c.cli.publish(sid, 0, order()).why, x2_gen.Refusal_why_unsettled)
        c.cli.frame(output(ask, 'stdout', 'x2db.appmsg  appmsg:%s  type:2147483653' % ORDER_ID))
        c.take()
        keyed = frame(x2_gen.KeyedMsg(key=b'k1', payload=order()))
        app = order() + keyed
        self.assertIsNone(c.cli.publish(sid, 0, app))
        self.assertEqual(app, order() + keyed)
        sent = [o for o in c.take() if isinstance(o, x2_gen.Seqmsg)]
        self.assertEqual(len(sent), 2)
        payloads = [bytes(s.payload) for s in sent]
        self.assertEqual(struct.unpack_from('<I', payloads[0])[0], 0x80000005)
        self.assertEqual(struct.unpack_from('<I', payloads[1], len(payloads[1]) - 12)[0], 0x80000005)
        self.assertIsNone(c.cli.publish_ack(rid(9), sid, order()))
        pubs = [o for o in c.cli.take() if isinstance(o, bytes)
                and int.from_bytes(o[:4], 'little') == x2_gen.UGPubMsg.TYPE]
        self.assertEqual(struct.unpack_from('<I', bytes(x2_gen.UGPubMsg.decode(pubs[0]).record))[0], 0x80000005)
        txn = x2_gen.Txnmsg(stream_id=sid, nmsg=2, payload=b''.join(payloads))
        c.cli.fetch(rid(2), sid, 0, 2, x2_gen.FetchFlags())
        c.take()
        c.cli.frame(frame(txn))
        recs = events(c.take(), x2_gen.UARecordsMsg)
        self.assertEqual(len(recs), 1)
        got = x2_gen.Txnmsg.decode(bytes(recs[0].txnmsg))
        p = bytes(got.payload)
        self.assertEqual(struct.unpack_from('<I', p)[0], 2004)
        self.assertEqual(struct.unpack_from('<I', p, len(p) - 12)[0], 2004)


    def test_publish_ack_tail(self):
        """Publish with an ack a payload whose frames end in bytes that no
        length frames, and check that the frames before them are checked and
        translated, as lib_x2cli walks them:
        1. Open a writer, and register the order layout.
        2. Publish an order followed by three stray bytes, and check that it is
           refused why 9.
        3. Settle the layout with 0x80000005, publish it again, and check that
           the record goes out with 0x80000005 in the order and the stray bytes
           as written."""
        c = Cli()
        ask = self.ask(c)
        sid = c.writer(eof=0)
        app = order() + b'\x01\x02\x03'
        self.assertEqual(c.cli.publish_ack(rid(9), sid, app).why, x2_gen.Refusal_why_unsettled)
        c.cli.frame(output(ask, 'stdout', 'x2db.appmsg  appmsg:%s  type:2147483653' % ORDER_ID))
        c.take()
        self.assertIsNone(c.cli.publish_ack(rid(9), sid, app))
        pubs = [o for o in c.cli.take() if isinstance(o, bytes)
                and int.from_bytes(o[:4], 'little') == x2_gen.UGPubMsg.TYPE]
        rec = bytes(x2_gen.UGPubMsg.decode(pubs[0]).record)
        self.assertEqual(struct.unpack_from('<I', rec)[0], 0x80000005)
        self.assertEqual(rec[12:], b'\x01\x02\x03')

    def test_query_answer_in(self):
        """Hand the client an answer to a query whose records carry the
        cluster's number, and check that the app reads each app message under
        its own number, as lib_x2cli's AppmsgIn gives it:
        1. Register the order layout, and settle it with 0x80000005.
        2. Hand the client a GUQueryRecMsg of a tombstone and a record that
           holds an order and a keyed message wrapping an order, each of
           0x80000005, and an order of 0x80000006, which the app never
           registered.
        3. Check that one UAGwMsg carries the answer, that both orders of
           0x80000005 read 2004, and that the order of 0x80000006 and the
           tombstone stay as the gateway sent them."""
        c = Cli()
        ask = self.ask(c)
        c.cli.frame(output(ask, 'stdout', 'x2db.appmsg  appmsg:%s  type:2147483653' % ORDER_ID))
        c.take()
        flags = x2_gen.KeyedFlags()
        flags.del_ = True
        tomb = frame(x2_gen.KeyedMsg(flags=flags, key=b'k0'))
        payload = order(0x80000005) + frame(x2_gen.KeyedMsg(key=b'k1', payload=order(0x80000005))) + \
            order(0x80000006)
        rec = frame(x2_gen.Txnmsg(nmsg=3, payload=payload))
        c.cli.frame(frame(x2_gen.GUQueryRecMsg(request_id=rid(20), rec=tomb + rec)))
        got = events(c.take(), x2_gen.UAGwMsg)
        self.assertEqual(len(got), 1)
        answer = x2_gen.GUQueryRecMsg.decode(bytes(got[0].msg))
        self.assertEqual(bytes(answer.rec[:len(tomb)]), tomb)
        p = bytes(x2_gen.Txnmsg.decode(bytes(answer.rec[len(tomb):])).payload)
        self.assertEqual(struct.unpack_from('<I', p)[0], 2004)
        self.assertEqual(struct.unpack_from('<I', p, len(p) - 24)[0], 2004)
        self.assertEqual(struct.unpack_from('<I', p, len(p) - 12)[0], 0x80000006)
        self.assertEqual(p[:12], order(2004))

class StoreClient:
    """The calls of x2.Client that x2.LayoutStore makes, kept for the test to
    read."""

    def __init__(self):
        self.next = 1
        self.calls = []

    def rid(self):
        ret = self.next
        self.next += 1
        return ret

    def request_id(self, rid):
        return x2_gen.RequestId(proc_id=ams_gen.ProcId(7), value=rid)

    def open(self, rid, name, mode='read'):
        self.calls.append(('open', rid, name, mode))

    def publish(self, sid, seq, recs):
        self.calls.append(('publish', sid))

    def sync(self, sid):
        self.calls.append(('sync', sid))

    def send(self, msg):
        self.calls.append(('send', type(msg).__name__))

    def close_open(self, rid):
        self.calls.append(('close', rid))

    def fetch(self, rid, sid, beg, end, flags):
        self.calls.append(('fetch', rid, sid, beg, end, flags.acklevel))

    def appmsg_register(self, text):
        self.calls.append(('register', text))


class TestLayoutStore(unittest.TestCase):
    def test_open_refused(self):
        """Refuse the store's write open of /sys/schema, and check that the
        store registers its layout without storing it, and keeps the refusal
        from the app:
        1. Log in, and check that the store opens /sys/schema in lane mode.
        2. Refuse the open with a gateway error, and check that the app hears
           nothing of it.
        3. End the open, and check that the app hears nothing, that the store
           registered the order layout once, and that it published, synced
           and fetched nothing.
        4. Hand the store a gateway error of another request, and check that
           it reaches the app."""
        store = x2.LayoutStore(ORDER)
        c = StoreClient()
        auth = ev.AuthOk('u', 'c', 0, 0)
        self.assertEqual(store.handle(c, auth), [auth])
        self.assertEqual(c.calls, [('open', 1, '/sys/schema', 'lane')])
        c.calls = []
        self.assertEqual(store.handle(c, ev.GwError(1, None, 0, 'no write access')), [])
        self.assertEqual(store.handle(c, ev.OpenEnd(1, 0, '')), [])
        self.assertEqual(c.calls, [('register', ORDER)])
        other = ev.GwError(9, None, 0, 'refused')
        self.assertEqual(store.handle(c, other), [other])

    def stored(self, acklevel):
        """A store of the order layout whose login at ACKLEVEL opened
        /sys/schema for write at eof 5 on lane 30, and whose sync answered eof
        7, and the client it called."""
        store = x2.LayoutStore(ORDER)
        c = StoreClient()
        store.handle(c, ev.AuthOk('u', 'c', acklevel, 0))
        self.assertEqual(store.handle(c, ev.Opened(1, 30, 5, 0, 0, False, '/sys/schema', write=True)), [])
        self.assertEqual(c.calls, [('open', 1, '/sys/schema', 'lane'), ('publish', 30), ('sync', 30)])
        c.calls = []
        self.assertEqual(store.handle(c, ev.SyncEnd(30, 7, x2_gen.UASyncEndMsg_why_answered)), [])
        return store, c

    def test_fetch_commit(self):
        """Answer the store's sync, and check that it fetches the last record
        at the cluster's acklevel and registers only once that fetch ends with
        retcode 0:
        1. Log in at acklevel 2, open /sys/schema for write at eof 5, and
           answer the sync with eof 7.
        2. Check that the store fetches [6, 7) of the lane at acklevel 2 under
           its own request id.
        3. Deliver the record under that id, and check that the app hears
           nothing and that the store registered nothing.
        4. End the fetch with retcode 0, and check that the app hears nothing,
           and that the store registered the order layout once and let
           /sys/schema go."""
        store, c = self.stored(2)
        self.assertEqual(c.calls, [('fetch', 2, 30, 6, 7, 2)])
        c.calls = []
        txn = frame(x2_gen.Txnmsg(nmsg=1, payload=b''))
        self.assertEqual(store.handle(c, ev.Records(2, 0, txn)), [])
        self.assertEqual(c.calls, [])
        self.assertEqual(store.handle(c, ev.FetchEnd(2, 0, '')), [])
        self.assertEqual(c.calls, [('register', ORDER), ('close', 1)])

    def test_eof_report_passes(self):
        """Hand the store eof reports of the app's watch while its fetch is
        out, and check that each reaches the app untouched:
        1. Log in at acklevel 2, open /sys/schema for write at eof 5, and
           answer the sync with eof 7.
        2. Hand the store a GUEofMsg at eof_level 7 under the store's fetch
           id, and one under another id, and check that each reaches the app
           as it is and that the store registered nothing."""
        store, c = self.stored(2)
        c.calls = []
        for r in (2, 9):
            report = ev.GwMsg(frame(x2_gen.GUEofMsg(request_id=c.request_id(r), acklevel=2,
                                                    eof_level=algo_gen.SeqType(7))))
            self.assertEqual(store.handle(c, report), [report])
        self.assertEqual(c.calls, [])

    def test_fetch_failed(self):
        """Refuse the store's fetch with a gateway error alone, as the x2cli
        library ends a refused fetch, and check that the store registers
        nothing and fetches again at the next sync answer:
        1. Log in at acklevel 2, open /sys/schema for write at eof 5, and
           answer the sync with eof 7.
        2. Deliver the record, and refuse the fetch with a gateway error.
        3. Check that the app hears none of it, and that the store registered
           nothing.
        4. Answer the open again at eof 7, as a reopen does, and answer its
           sync with eof 8.  Check that the store fetches [7, 8) again.
        5. Deliver the record and end the fetch with retcode 0, and check that
           the store registers the order layout and lets /sys/schema go."""
        store, c = self.stored(2)
        c.calls = []
        txn = frame(x2_gen.Txnmsg(nmsg=1, payload=b''))
        self.assertEqual(store.handle(c, ev.Records(2, 0, txn)), [])
        self.assertEqual(store.handle(c, ev.GwError(2, None, 0, 'refused')), [])
        self.assertEqual(c.calls, [])
        self.assertEqual(store.handle(c, ev.Opened(1, 30, 7, 0, 0, True, '/sys/schema', write=True)), [])
        self.assertEqual(store.handle(c, ev.SyncEnd(30, 8, x2_gen.UASyncEndMsg_why_answered)), [])
        self.assertEqual(c.calls, [('publish', 30), ('sync', 30), ('fetch', 2, 30, 7, 8, 2)])
        c.calls = []
        self.assertEqual(store.handle(c, ev.Records(2, 0, txn)), [])
        self.assertEqual(store.handle(c, ev.FetchEnd(2, 0, '')), [])
        self.assertEqual(c.calls, [('register', ORDER), ('close', 1)])

    def test_sync_eof_zero(self):
        """Answer the store's sync with eof 0, as when the gateway took none
        of its records, and check that the store registers at once, so the
        office's refusal reaches the app:
        1. Log in at acklevel 2, and open /sys/schema for write at eof 0.
        2. Answer the sync with eof 0.
        3. Check that the store fetches nothing, registers the order layout
           and lets /sys/schema go."""
        store = x2.LayoutStore(ORDER)
        c = StoreClient()
        store.handle(c, ev.AuthOk('u', 'c', 2, 0))
        store.handle(c, ev.Opened(1, 30, 0, 0, 0, False, '/sys/schema', write=True))
        c.calls = []
        self.assertEqual(store.handle(c, ev.SyncEnd(30, 0, x2_gen.UASyncEndMsg_why_answered)), [])
        self.assertEqual(c.calls, [('register', ORDER), ('close', 1)])

    def test_fetch_empty(self):
        """End the store's fetch with retcode 0 before it delivers its record,
        and check that the store registers nothing:
        1. Log in at acklevel 2, open /sys/schema for write at eof 5, and
           answer the sync with eof 7.
        2. End the fetch with retcode 0, and check that the app hears nothing
           and that the store registered nothing and kept /sys/schema."""
        store, c = self.stored(2)
        c.calls = []
        self.assertEqual(store.handle(c, ev.FetchEnd(2, 0, '')), [])
        self.assertEqual(c.calls, [])



if __name__ == '__main__':
    unittest.main()
