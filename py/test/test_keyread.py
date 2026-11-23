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
# Source: py/test/test_keyread.py
#

"""The tests of the key read x2.KeyRead.  They answer a KeyRead's open and
queries frame by frame from the scripted gateway.  test_lib_x2prot.py holds the
address parser it reads with to the cases of lib_x2prot's C++ unit tests."""

import threading
import unittest

from gen import x2_gen

import x2
from test.fakegw import WAIT, Gateway, Run, read_id, txn


def key_frame(key):
    """The bytes of one x2.Key frame holding KEY."""
    msg = x2_gen.Key(key=key)
    buf = bytearray(msg.size())
    msg.encode_into(buf)
    return bytes(buf)


def rec_frame(msg):
    """The bytes of MSG, as a GUQueryRecMsg carries it."""
    buf = bytearray(msg.size())
    msg.encode_into(buf)
    return bytes(buf)


class Reader:
    """A KeyRead of ADDR started from the run's handler once the client logs
    in.  RECS holds the data of each record, ERR the error the read ended with,
    and ENDED is set once it ended."""

    def __init__(self, address):
        self.recs = []
        self.ended = threading.Event()
        self.err = None
        self.kr = x2.KeyRead(address, self.on_rec, self.on_end)

    def on_rec(self, c, rec):
        self.recs.append(rec.data)

    def on_end(self, c, err):
        self.err = err
        self.ended.set()

    def __call__(self, c, e):
        if isinstance(e, x2.AuthOk):
            if self.kr.open_rid is None:
                self.kr.start(c)
        else:
            self.kr.handle(c, e)


class BadAddr(unittest.TestCase):

    def test_bad_addr(self):
        """Construct a KeyRead on five addresses it does not read, and check
        that each raises ValueError: a path with no key part, a history window
        that needs the history's eof, a key follow, and a history window on a
        prefix and on the empty prefix, which the C++ x2read refuses too."""
        for spec in ('/public/kv', '/public/kv[a]@eof-5..eof-2', '/public/kv[a]@..',
                     '/public/kv[a%]@-10..', '/public/kv[]@-3..'):
            with self.assertRaises(ValueError):
                x2.KeyRead(spec, None, None)


class Read(unittest.TestCase):
    """A KeyRead against the scripted gateway."""

    def start(self, address):
        self.gw = Gateway()
        self.reader = Reader(address)
        self.run_ = Run(x2.Options(self.gw.addr, hb=False, conn_backoff=0, conn_max_retry=3),
                        self.reader)
        self.far = self.gw.accept()
        self.far.login()

    def tearDown(self):
        self.run_.leave()
        self.far.close()
        self.gw.close()

    def wait_end(self):
        if not self.reader.ended.wait(WAIT):
            raise AssertionError('the read did not end in time')

    def test_pages(self):
        """Read a range over two pages, and check that the second page starts
        at the first page's resume key:
        1. Answer the open of /public/kv with one stream.
        2. Check that the first query asks for keys a to m of the stream's
           keyed index.
        3. Answer two records and the resume key c, and end the page.
        4. Check that the second query starts at c, answer one record, and end
           it.
        5. Check that the read ended with no error and holds the three
           records."""
        self.start('/public/kv[a]..[m]')
        sid = read_id(7)
        self.far.answer_open(sid, 10, name=b'/public/kv')
        q = self.far.expect(x2_gen.UGQueryRangeMsg)
        self.assertEqual((bytes(q.index.ch), q.max_key, bytes(q.bound)),
                         (b'', 256, key_frame(b'a') + key_frame(b'm')))
        self.far.send(x2_gen.GUQueryRecMsg(request_id=q.request_id, rec=rec_frame(txn(sid, 3, [b'a1']))),
                      x2_gen.GUQueryRecMsg(request_id=q.request_id, rec=rec_frame(txn(sid, 5, [b'b1']))),
                      x2_gen.GUQueryRecMsg(request_id=q.request_id, rec=key_frame(b'c')),
                      x2_gen.GUEndRequestMsg(request_id=q.request_id))
        q2 = self.far.expect(x2_gen.UGQueryRangeMsg)
        self.assertNotEqual(q2.request_id.value, q.request_id.value)
        self.assertEqual(bytes(q2.bound), key_frame(b'c') + key_frame(b'm'))
        self.far.send(x2_gen.GUQueryRecMsg(request_id=q2.request_id, rec=rec_frame(txn(sid, 8, [b'k1']))),
                      x2_gen.GUEndRequestMsg(request_id=q2.request_id))
        self.wait_end()
        self.assertIsNone(self.reader.err)
        self.assertEqual(self.reader.recs, [b'a1', b'b1', b'k1'])

    def test_reconnect_asks_the_page_again(self):
        """Cut the connection in the middle of a page, and check that the read
        asks for the whole page again once the stream reopens:
        1. Answer the open, and deliver one record of the first page.
        2. Cut the connection, and answer the login and the reopen.
        3. Check that a query with a new request id asks for keys a to m again.
        4. Answer the page in full, and end it.
        5. Check that the read ended with no error, and that the first record
           arrived twice."""
        self.start('/public/kv[a]..[m]')
        sid = read_id(7)
        self.far.answer_open(sid, 10, name=b'/public/kv')
        q = self.far.expect(x2_gen.UGQueryRangeMsg)
        self.far.send(x2_gen.GUQueryRecMsg(request_id=q.request_id, rec=rec_frame(txn(sid, 3, [b'a1']))))
        self.run_.wait(lambda e: isinstance(e, x2.GwMsg))
        self.far.close()
        self.far = self.gw.accept()
        self.far.login()
        self.far.answer_open(sid, 10, name=b'/public/kv')
        q2 = self.far.expect(x2_gen.UGQueryRangeMsg)
        self.assertNotEqual(q2.request_id.value, q.request_id.value)
        self.assertEqual(bytes(q2.bound), key_frame(b'a') + key_frame(b'm'))
        self.far.send(x2_gen.GUQueryRecMsg(request_id=q2.request_id, rec=rec_frame(txn(sid, 3, [b'a1']))),
                      x2_gen.GUQueryRecMsg(request_id=q2.request_id, rec=rec_frame(txn(sid, 5, [b'b1']))),
                      x2_gen.GUEndRequestMsg(request_id=q2.request_id))
        self.wait_end()
        self.assertIsNone(self.reader.err)
        self.assertEqual(self.reader.recs, [b'a1', b'a1', b'b1'])

    def test_refused(self):
        """Refuse the query, and check that the read ends with x2.Refused."""
        self.start('/public/kv[a]')
        sid = read_id(7)
        self.far.answer_open(sid, 10, name=b'/public/kv')
        q = self.far.expect(x2_gen.UGQueryRangeMsg)
        self.far.send(x2_gen.GUErrorMsg(request_id=q.request_id,
                                        reason=x2_gen.Reason(x2_gen.Reason_Unauthorized)),
                      x2_gen.GUEndRequestMsg(request_id=q.request_id))
        self.wait_end()
        self.assertIsInstance(self.reader.err, x2.Refused)

    def test_foreign_error(self):
        """Pass the read an error under no request id, as the x2cli library
        reports an error of its own, while its stream has no query out, and
        check that the read leaves the error:
        1. Answer the open with one stream, and before the open ends pass the
           read the error.
        2. Check that the read did not take it.
        3. End the open, and answer the page with one record.
        4. Check that the read ended with no error and holds the record."""
        self.start('/public/kv[a]')
        sid = read_id(7)
        err = x2.GwError(None, None, 0, 'not the read\'s')
        msg = self.far.expect(x2_gen.UGOpenStreamMsg)
        self.far.send(x2_gen.GUOpenStreamResponseMsg(request_id=msg.request_id, stream_id=sid,
                                                     end_seq=10, name=b'/public/kv'))
        self.run_.wait(lambda e: isinstance(e, x2.Opened))
        self.assertFalse(self.run_.call(lambda c: self.reader.kr.handle(c, err)))
        self.far.send(x2_gen.GUEndRequestMsg(request_id=msg.request_id))
        q = self.far.expect(x2_gen.UGQueryRangeMsg)
        self.far.send(x2_gen.GUQueryRecMsg(request_id=q.request_id, rec=rec_frame(txn(sid, 3, [b'a1']))),
                      x2_gen.GUEndRequestMsg(request_id=q.request_id))
        self.wait_end()
        self.assertIsNone(self.reader.err)
        self.assertEqual(self.reader.recs, [b'a1'])

    def test_hist_query(self):
        """Check that a key's history asks the index for that key with the
        window its range names: the newest two of key a of index card."""
        self.start('/public/kv:card[a]@-2..')
        sid = read_id(7)
        self.far.answer_open(sid, 10, name=b'/public/kv')
        q = self.far.expect(x2_gen.UGQueryIndexRecMsg)
        self.assertEqual((bytes(q.index.ch), bytes(q.key), q.lastn, q.start, q.end),
                         (b'card', b'a', 2, 0, 0))
        self.far.send(x2_gen.GUEndRequestMsg(request_id=q.request_id))
        self.wait_end()
        self.assertIsNone(self.reader.err)


if __name__ == '__main__':
    unittest.main()
