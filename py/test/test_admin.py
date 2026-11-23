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
# Source: py/test/test_admin.py
#

"""The tests of x2.Admin against the scripted gateway.  Each test answers the
commands the app sends frame by frame, and checks the ends that Admin reports."""

import unittest

import x2
from gen import x2_gen
from test.fakegw import Gateway, Run, WAIT


class Base(unittest.TestCase):
    """A run logged in to the scripted gateway, with an Admin in its handler.
    ENDS holds every AdminEnd the Admin reported, in order."""

    def setUp(self):
        self.gw = Gateway()
        self.admin = x2.Admin()
        self.ends = []
        self.run_ = Run(x2.Options(self.gw.addr, hb=False, conn_max_retry=1, conn_backoff=0),
                        self.on_event)
        self.far = self.gw.accept()
        self.far.login()
        self.run_.wait(x2.AuthOk)

    def on_event(self, c, e):
        self.ends += self.admin.handle(e)

    def tearDown(self):
        self.run_.leave()
        self.far.close()
        self.gw.close()

    def wait_ends(self, n):
        """Wait until the Admin reported N ends, and return all of them."""
        self.run_.wait(lambda e: len(self.ends) >= n)
        return list(self.ends)


class TestAdmin(Base):
    # Send each Admin call, and check that each one sends its command line, that
    # a command the cluster refuses ends with an AdminError carrying its stderr
    # text, and that the others end with no error:
    # 1. Call every Admin call, one of them for a path that the gateway refuses.
    # 2. Answer each command, failing the create of /public/missing/x.
    # 3. Check that the gateway received the six command lines in order.
    # 4. Check that every command but the refused one ended with no error.
    # 5. Check that the refused one ended with status 1 and the stderr text.
    def test_commands(self):
        def calls(c):
            a = self.admin
            rids = [c.rid() for _ in range(6)]
            refused = [a.create_stream(c, rids[0], '/public/orders'),
                       a.create_dir(c, rids[1], '/public/eu'),
                       a.create_part(c, rids[2], '/public/lb', 8),
                       a.acl_add(c, rids[3], '/public/orders', 'bob', '+rw'),
                       a.acl_del(c, rids[4], '/public/orders', 'bob'),
                       a.create_stream(c, rids[5], '/public/missing/x')]
            return rids, refused
        rids, refused = self.run_.call(calls)
        self.assertEqual(refused, [None] * 6)
        got = [self.far.answer_cmd(fail='path: parent path does not exist: /public/missing'
                                   if i == 5 else None) for i in range(6)]
        self.assertEqual(got, [
            'path /public/orders -create',
            'path /public/eu -create -t:dir',
            'path /public/lb -create -npart:8',
            'acl /public/orders -addperm:bob:+rw',
            'acl /public/orders -delperm:bob',
            'path /public/missing/x -create'])
        ends = {e.request_id: e.err for e in self.wait_ends(6)}
        for rid in rids[:5]:
            self.assertIsNone(ends[rid])
        err = ends[rids[5]]
        self.assertIsInstance(err, x2.AdminError)
        self.assertEqual(err.status, 1)
        self.assertIn('parent path does not exist', err.text)

    # Send a command with a value that ssim quotes, and check that the line
    # quotes it:
    # 1. Create a stream whose path holds a space.
    # 2. Check that the gateway received the path in quotes.
    def test_value_is_quoted(self):
        self.run_.call(lambda c: self.admin.create_stream(c, c.rid(), '/public/a b'))
        self.assertEqual(self.far.answer_cmd(), 'path "/public/a b" -create')

    # Answer a command with stderr text and status 0, as x2gw answers with a
    # notice, and check that the command ends with no error:
    # 1. Create a stream.
    # 2. Answer it with a notice on stderr and the status 0.
    # 3. Check that the create ended with no error.
    def test_notice_is_success(self):
        rid = self.run_.call(lambda c: c.rid())
        self.run_.call(lambda c: self.admin.create_stream(c, rid, '/public/orders'))
        self.far.answer_cmd(notice='path: /public/orders already exists')
        ends = self.wait_ends(1)
        self.assertEqual([(e.request_id, e.err) for e in ends], [(rid, None)])

    # Reuse the request id of a command in flight, and check that Admin refuses
    # the second call and keeps the first:
    # 1. Create a stream, and leave the command unanswered.
    # 2. Create a second stream under the same request id.
    # 3. Check that the second call returns a Refusal with why in_use.
    # 4. Answer the first command, and check that it ends with no error.
    def test_rid_in_use(self):
        rid = self.run_.call(lambda c: c.rid())
        self.assertIsNone(self.run_.call(lambda c: self.admin.create_stream(c, rid, '/public/a')))
        ref = self.run_.call(lambda c: self.admin.create_stream(c, rid, '/public/b'))
        self.assertIsInstance(ref, x2.Refusal)
        self.assertEqual(ref.why, x2_gen.Refusal_why_in_use)
        self.assertEqual(self.far.answer_cmd(), 'path /public/a -create')
        ends = self.wait_ends(1)
        self.assertEqual([(e.request_id, e.err) for e in ends], [(rid, None)])

    # Create a partitioned directory with a bad partition count, and check that
    # Admin raises before it sends, and sends 0 and the u32 maximum:
    # 1. Call create_part with -1, 2**32, a float and a bool, with no client,
    #    since the check comes before the send.
    # 2. Check that each raises ValueError or TypeError.
    # 3. Call create_part with 0 and 2**32-1, and check the two lines sent.
    def test_npart_is_u32(self):
        for npart, exc in ((-1, ValueError), (2**32, ValueError), (1.5, TypeError), (True, TypeError)):
            with self.assertRaises(exc):
                self.admin.create_part(None, 1, '/public/lb', npart)
        self.run_.call(lambda c: self.admin.create_part(c, c.rid(), '/public/lb', 0))
        self.run_.call(lambda c: self.admin.create_part(c, c.rid(), '/public/lb', 2**32 - 1))
        self.assertEqual(self.far.answer_cmd(), 'path /public/lb -create -npart:0')
        self.assertEqual(self.far.answer_cmd(), 'path /public/lb -create -npart:4294967295')

    # Lose the connection while a command waits for its answer, and check that
    # the command ends with AdminLost:
    # 1. Create a stream, and leave the command unanswered.
    # 2. Cut the connection once the gateway received the command.
    # 3. Check that the create ended with AdminLost.
    def test_lost(self):
        rid = self.run_.call(lambda c: c.rid())
        self.run_.call(lambda c: self.admin.create_stream(c, rid, '/public/orders'))
        self.far.answer_cmd(hold=True)
        self.far.close()
        ends = self.wait_ends(1)
        self.assertEqual(len(ends), 1)
        self.assertEqual(ends[0].request_id, rid)
        self.assertIsInstance(ends[0].err, x2.AdminLost)


if __name__ == '__main__':
    unittest.main()
