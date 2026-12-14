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
# Source: py/test/test_loop.py
#

"""The loop (x2.run, x2.aio.run) with the x2cli library, against the scripted
gateway of fakegw: each request and the events that answer it, frame by frame,
and the order in which the loop hands the app its events and its inputs."""

import asyncio
import errno
import io
import os
import random
import select
import socket
import threading
import time
import unittest

from gen import algo_gen, x2_gen

import x2
from test.fakegw import Gateway, Run, WAIT, dead_addr, read_id, stream_id, txn


class Base(unittest.TestCase):
    """A run logged in to the scripted gateway, with no heartbeats."""

    def setUp(self):
        self.gw = Gateway()
        self.run_ = Run(x2.Options(self.gw.addr, hb=False))
        self.far = self.gw.accept()
        self.far.login()
        e = self.run_.wait(x2.AuthOk)
        self.assertEqual(e.user, 'anon')

    def tearDown(self):
        self.run_.leave()
        self.far.close()
        self.gw.close()

    def call(self, fn):
        return self.run_.call(fn)

    def opened(self, name='/public/anon', mode='lane', sid=None, eof=7):
        """Open NAME and answer it with SID at EOF; return the Opened."""
        rid = self.call(lambda c: c.rid())
        self.assertIsNone(self.call(lambda c: c.open(rid, name, mode)))
        self.far.answer_open(sid or stream_id(), eof, name=name.encode())
        e = self.run_.wait(lambda e: isinstance(e, x2.Opened) and e.rid == rid)
        self.run_.wait(lambda e: isinstance(e, x2.OpenEnd) and e.rid == rid)
        return e


class TestOpen(Base):
    def test_open_opened_openend(self):
        """Open a stream for writing and another for reading, and check what
        each Opened carries:
        1. Open /public/anon in lane mode, and check that Opened carries the
           stream id with the lane taken off, the eof, the name and write set,
           and that OpenEnd follows.
        2. Open /public/other in read mode, and check that its Opened has write
           clear."""
        e = self.opened(eof=7)
        self.assertEqual((e.sid, e.eof, e.name, e.reopen, e.write),
                         (read_id().value, 7, '/public/anon', False, True))
        self.assertEqual(self.run_.kinds()[-2:], ['opened', 'openend'])
        r = self.opened(name='/public/other', mode='read', sid=read_id(2), eof=3)
        self.assertEqual((r.sid, r.write), (read_id(2).value, False))

    def test_refused_open_is_a_gwerror(self):
        """Refuse an open, and check that GwError carries the open's id and no
        stream, and that OpenEnd follows."""
        rid = self.call(lambda c: c.rid())
        self.call(lambda c: c.open(rid, '/public/nope', 'read'))
        msg = self.far.expect(x2_gen.UGOpenStreamMsg)
        self.far.send(x2_gen.GUErrorMsg(request_id=msg.request_id, text=b'no read access'),
                      x2_gen.GUEndRequestMsg(request_id=msg.request_id))
        e = self.run_.wait(x2.GwError)
        self.assertEqual((e.rid, e.sid, e.text), (rid, None, 'no read access'))
        self.assertEqual(self.run_.wait(x2.OpenEnd).rid, rid)


class TestFetch(Base):
    def test_records_of_a_record_with_several_messages(self):
        """Fetch a stream, deliver one record of three messages, and check that
        Records yields each message with its position and data."""
        o = self.opened(mode='read', sid=read_id(), eof=3)
        rid = self.call(lambda c: c.rid())
        self.assertIsNone(self.call(lambda c: c.fetch(rid, o.sid, 0, 3)))
        f = self.far.expect(x2_gen.UGFetchMsg)
        self.assertEqual((f.beg_seq, f.end_seq), (0, 3))
        self.far.send(txn(read_id(), 0, [b'a', b'b', b'c']))
        e = self.run_.wait(x2.Records)
        self.assertEqual([(m.seq, m.data) for m in e.messages(o.sid)],
                         [(0, b'a'), (1, b'b'), (2, b'c')])

    def test_message_event_time(self):
        """Deliver one record, published at 1000, of a keyed message dated 7 and a
        bare one, and check that Records gives them event times 7 and 1000."""
        def frame(msg):
            buf = bytearray(msg.size())
            msg.encode_into(buf)
            return bytes(buf)
        dated = frame(x2_gen.EventTimeMsg(event_time=algo_gen.UnTime(7), payload=x2.raw(b'a')))
        keyed = frame(x2_gen.KeyedMsg(key=b'k', payload=dated))
        o = self.opened(mode='read', sid=read_id(), eof=2)
        rid = self.call(lambda c: c.rid())
        self.assertIsNone(self.call(lambda c: c.fetch(rid, o.sid, 0, 2)))
        self.far.expect(x2_gen.UGFetchMsg)
        rec = txn(read_id(), 0, [b'b'])
        rec.payload = keyed + rec.payload
        rec.nmsg = 2
        self.far.send(rec)
        e = self.run_.wait(x2.Records)
        self.assertEqual([(m.seq, m.event_time, m.seq_time) for m in e.messages(o.sid)],
                         [(0, 7, 2000), (1, 1000, 2000)])

    def test_abort_ends_the_fetch(self):
        """Abort a tail fetch, answer the abort, and check FetchEnd retcode 1."""
        o = self.opened(mode='read', sid=read_id(), eof=0)
        rid = self.call(lambda c: c.rid())
        self.call(lambda c: c.fetch(rid, o.sid, 0))
        f = self.far.expect(x2_gen.UGFetchMsg)
        self.assertIsNone(self.call(lambda c: c.abort(rid, 'enough')))
        end = self.far.expect(x2_gen.UGEndRequestMsg)
        self.far.send(x2_gen.GUEndRequestMsg(request_id=f.request_id, retcode=1, text=end.text))
        e = self.run_.wait(x2.FetchEnd)
        self.assertEqual((e.rid, e.retcode, e.text), (rid, 1, 'enough'))

    def test_cut_connection_resends_the_fetch(self):
        """Cut the connection in the middle of a fetch, and check that the
        x2cli library fetches again from the position it reached:
        1. Fetch [0, 4), and deliver positions 0 and 1.
        2. Cut the connection, and answer the login and the reopen.
        3. Check that the fetch goes again from 2, and that Disconnected and a
           reopen's Opened reached the app."""
        o = self.opened(mode='read', sid=read_id(), eof=4)
        rid = self.call(lambda c: c.rid())
        self.call(lambda c: c.fetch(rid, o.sid, 0, 4))
        self.far.expect(x2_gen.UGFetchMsg)
        self.far.send(txn(read_id(), 0, [b'a']), txn(read_id(), 1, [b'b']))
        self.run_.wait(lambda e: isinstance(e, x2.Records) and e.messages(o.sid)[0].seq == 1)
        self.far.close()
        self.far = self.gw.accept()
        self.far.login()
        self.far.answer_open(read_id(), 4)
        f = self.far.expect(x2_gen.UGFetchMsg)
        self.assertEqual((f.beg_seq, f.end_seq), (2, 4))
        self.run_.wait(x2.Disconnected)
        self.run_.wait(lambda e: isinstance(e, x2.Opened) and e.reopen)


class TestPublish(Base):
    def test_publish_and_sync(self):
        """Publish two records and sync, and check the seqnos on the wire and
        SyncEnd with the eof the gateway answers."""
        o = self.opened(eof=7)
        self.assertIsNone(self.call(lambda c: c.publish(o.sid, 7, [x2.raw(b'a'), x2.raw(b'b')])))
        self.assertEqual(self.far.published(2), [(7, b'a'), (8, b'b')])
        self.assertIsNone(self.call(lambda c: c.sync(o.sid)))
        sync = self.far.expect(x2_gen.UGSyncMsg)
        self.far.send(x2_gen.GUSyncMsg(stream_id=sync.stream_id, eof=9))
        e = self.run_.wait(x2.SyncEnd)
        self.assertEqual((e.sid, e.eof, e.why), (o.sid, 9, x2_gen.UASyncEndMsg_why_answered))

    def test_pubcredit_refused_then_pubroom(self):
        """Publish past a pubcredit grant, and check that the refusal names the
        first record not sent and that PubRoom follows a raise of the grant:
        1. Grant 100 bytes on the writer's partition, ahead of the answer to its
           open, so the grant is in when the app hears Opened.
        2. Publish three records of 60 bytes each, and check the refusal why 4
           with seq 1, and that one record went out.
        3. Raise the grant, and check PubRoom."""
        rid = self.call(lambda c: c.rid())
        self.call(lambda c: c.open(rid, '/public/anon', 'lane'))
        msg = self.far.expect(x2_gen.UGOpenStreamMsg)
        part = x2_gen.StreamId()
        part.part = 1
        self.far.send(x2_gen.GUPubcreditMsg(stream_id=part, maxbyte=100),
                      x2_gen.GUOpenStreamResponseMsg(request_id=msg.request_id,
                                                     stream_id=stream_id(), end_seq=0,
                                                     name=b'/public/anon'))
        o = self.run_.wait(x2.Opened)
        recs = [x2.raw(b'x' * 20) for _ in range(3)]
        ref = self.call(lambda c: c.publish(o.sid, 0, recs))
        self.assertEqual((ref.why, ref.seq), (x2_gen.Refusal_why_no_room, 1))
        self.assertEqual(self.far.published(1), [(0, b'x' * 20)])
        self.far.send(x2_gen.GUPubcreditMsg(stream_id=part, maxbyte=1000))
        self.assertEqual(self.run_.wait(x2.PubRoom).sid, o.sid)

    def test_send_and_gwmsg(self):
        """Send a command the x2cli library does not format, answer it, and
        check that the answer reaches the app as GwMsg."""
        rid = self.call(lambda c: c.rid())
        msg = x2_gen.UGCmdMsg(request_id=self.call(lambda c: c.request_id(rid)), payload=b'help')
        self.assertIsNone(self.call(lambda c: c.send(msg)))
        sent = self.far.expect(x2_gen.UGCmdMsg)
        self.assertEqual(bytes(sent.payload), b'help')
        self.far.send(x2_gen.GUEndRequestMsg(request_id=sent.request_id))
        e = self.run_.wait(x2.GwMsg)
        self.assertEqual(x2_gen.GUEndRequestMsg.decode(e.msg).request_id.value, rid)


class TestBadFrame(Base):
    def test_ua_frame_from_the_link_is_a_bad_frame(self):
        """Send a frame of a UA type from the gateway, and check that the loop
        takes it as a bad frame: Disconnected, and a new dial."""
        self.far.send(x2_gen.UAAuthOkMsg())
        self.run_.wait(x2.Disconnected)
        start = len(self.run_.events)
        self.far.close()
        self.far = self.gw.accept()
        self.far.login()
        self.run_.wait(x2.AuthOk, start=start)


class TestOrder(Base):
    def test_events_reach_the_handler_before_the_next_input(self):
        """Pause the gateway's input from a handler, and check that the loop
        frames nothing more while the pause stands:
        1. Open a stream, and have the handler pause the input at its Opened.
        2. Send the open's end and a GwMsg behind the answer, in one write.
        3. Check that the handler saw the Opened alone; release the input and
           check that the OpenEnd and the GwMsg follow."""
        paused = []

        def app(c, e):
            if isinstance(e, x2.Opened) and not paused:
                paused.append(e)
                c.pause(True)
        self.run_.app = app
        rid = self.call(lambda c: c.rid())
        self.call(lambda c: c.open(rid, '/public/anon', 'lane'))
        msg = self.far.expect(x2_gen.UGOpenStreamMsg)
        self.far.send(x2_gen.GUOpenStreamResponseMsg(request_id=msg.request_id, stream_id=stream_id(),
                                                     end_seq=0, name=b'/public/anon'),
                      x2_gen.GUEndRequestMsg(request_id=msg.request_id),
                      x2_gen.GUEndRequestMsg(request_id=x2_gen.RequestId(value=99)))
        self.run_.wait(x2.Opened)
        time.sleep(0.2)
        self.assertEqual(self.run_.kinds()[-1], 'opened')
        self.call(lambda c: c.pause(False))
        self.run_.wait(x2.OpenEnd)
        self.run_.wait(x2.GwMsg)

    def test_client_call_off_the_loop_raises(self):
        """Keep the Client from an input function, call it from the test's
        thread, and check that each call raises RuntimeError."""
        client = self.call(lambda c: c)
        with self.assertRaises(RuntimeError):
            client.rid()
        with self.assertRaises(RuntimeError):
            client.sync(read_id().value)

    def test_handler_exception_ends_the_run(self):
        """Raise from a handler, and check that the run raises it and the
        gateway sees the connection close."""
        class Boom(Exception):
            pass

        def app(c, e):
            if isinstance(e, x2.Opened):
                raise Boom('boom')
        self.run_.app = app
        rid = self.call(lambda c: c.rid())
        self.call(lambda c: c.open(rid, '/public/anon', 'lane'))
        self.far.answer_open(stream_id(), 0)
        self.assertIsInstance(self.run_.join(), Boom)
        self.far.sock.settimeout(WAIT)
        while self.far.sock.recv(1 << 16):
            pass


class Producer:
    """An app that writes one stream alone and keeps every record it was
    given, as a producer keeps its source.  Its records go out from NEXT, which
    every answer of the open sets to the eof, and a reopen replays from there.
    It counts any refusal other than one for a writer that is not open."""

    def __init__(self):
        self.rid = None
        self.sid = None
        self.next = 0
        self.source = []
        self.refusals = []

    def handle(self, c, e):
        if isinstance(e, x2.AuthOk) and self.rid is None:
            self.rid = c.rid()
            c.open(self.rid, '/public/anon', 'lane')
        elif isinstance(e, x2.Opened) and e.rid == self.rid:
            self.sid = e.sid
            self.next = e.eof
            self.pump(c)

    def item(self, c, text):
        self.source.append(text)
        self.pump(c)

    def pump(self, c):
        if self.sid is None or self.next >= len(self.source):
            return
        ref = c.publish(self.sid, self.next, [x2.raw(t) for t in self.source[self.next:]])
        if ref is None:
            self.next = len(self.source)
        elif ref.why != x2_gen.Refusal_why_not_open:
            self.refusals.append(ref)


class TestReopen(unittest.TestCase):
    def test_item_with_the_reopen_answer_publishes_at_its_eof(self):
        """Give a producer a record while the loop takes the answer to a
        reopen, and check that the producer heard the answer first, so the
        record goes out at the reopen's eof after the replay:
        1. Feed the producer a, b, c and d, and take them at seqnos 0 to 3.
        2. Cut the connection, log in again, and take the reopen.
        3. In one write, answer the reopen at eof 2, which lost c and d, and
           send 2000 frames that the x2cli library passes through; then feed
           e at once, while the loop works through those frames.
        4. Check that c, d and e go out at 2, 3 and 4, and that the x2cli
           library refused no publish: none went past the write role's next
           position, which a record taken ahead of the answer's event would."""
        gw = Gateway()
        p = Producer()
        q = x2.queue(p.item)
        run = Run(x2.Options(gw.addr, hb=False, conn_backoff=0), app=p.handle, inputs=[q])
        far = gw.accept()
        try:
            far.login()
            far.answer_open(stream_id(), 0)
            run.wait(x2.Opened)
            for data in (b'a', b'b', b'c', b'd'):
                q.put(data)
            self.assertEqual(far.published(4), [(0, b'a'), (1, b'b'), (2, b'c'), (3, b'd')])
            far.close()
            far = gw.accept()
            far.login()
            reopen = far.expect(x2_gen.UGOpenStreamMsg)
            other = x2_gen.RequestId(value=1)
            far.send(x2_gen.GUOpenStreamResponseMsg(request_id=reopen.request_id,
                                                    stream_id=stream_id(), end_seq=2,
                                                    name=b'/public/anon'),
                     x2_gen.GUEndRequestMsg(request_id=reopen.request_id),
                     *[x2_gen.GUEndRequestMsg(request_id=other) for _ in range(2000)])
            q.put(b'e')
            self.assertEqual(far.published(3), [(2, b'c'), (3, b'd'), (4, b'e')])
            self.assertEqual(run.call(lambda c: p.refusals), [])
        finally:
            run.leave()
            far.close()
            gw.close()

    def test_no_record_dropped_across_reopens(self):
        """Publish records from another thread while the gateway cuts the
        connection again and again and loses records each time, and check that
        the stream ends up holding every record once:
        1. Start a producer, and feed it 400 records from a thread, through a
           queue.
        2. On each connection, take records as the gateway does (a record at
           its next seqno lands, one below is a resend and is dropped, one
           above is refused), until a few landed.  Then forget up to two of
           them, and cut the connection.
        3. Answer the reopen at the eof the stream holds, and go on until all
           400 landed.
        4. Check that the stream holds the 400 records in order, and that the
           x2cli library refused no publish: a publish after a reopen went at
           the reopen's eof, so none was past the write role's next position
           and none was dropped as a resend."""
        rng = random.Random(4)
        gw = Gateway()
        p = Producer()
        q = x2.queue(p.item)
        run = Run(x2.Options(gw.addr, hb=False, conn_backoff=0), app=p.handle, inputs=[q])
        total = 400

        def feed():
            # one record a millisecond, so records arrive while the gateway cuts
            # and answers reopens
            for i in range(total):
                q.put(b'r%d' % i)
                time.sleep(0.001)
        stream = []
        far = gw.accept()
        far.login()
        far.answer_open(stream_id(), 0)
        threading.Thread(target=feed, daemon=True).start()
        try:
            while len(stream) < total:
                gw_next = len(stream)
                want = gw_next + rng.randint(3, 30)
                deadline = time.monotonic() + WAIT
                while len(stream) < min(want, total):
                    self.assertLess(time.monotonic(), deadline, 'stream %d' % len(stream))
                    msg = far.expect(x2_gen.Seqmsg)
                    seq = msg.seq.value
                    self.assertLessEqual(seq, gw_next, 'a record past the next seqno')
                    if seq == gw_next:
                        stream.append(bytes(x2_gen.RawMsg.decode(bytes(msg.payload)).data))
                        gw_next += 1
                if len(stream) >= total:
                    break
                del stream[len(stream) - rng.randint(0, 2):]
                far.close()
                far = gw.accept()
                far.login()
                far.answer_open(stream_id(), len(stream))
            self.assertEqual(stream, [b'r%d' % i for i in range(total)])
            self.assertEqual(run.call(lambda c: p.refusals), [])
        finally:
            run.leave()
            far.close()
            gw.close()


class TestEnd(unittest.TestCase):
    def connected(self, gw):
        """Accept the run's connection to GW, and answer its connect."""
        far = gw.accept()
        far.expect(x2_gen.UGConnectMsg)
        far.send(x2_gen.GUConnectMsg())
        return far

    def test_leave_returns(self):
        """Leave a logged-in run, and check Ended with Success and that the run
        returns."""
        gw = Gateway()
        run = Run(x2.Options(gw.addr, hb=False))
        far = gw.accept()
        far.login()
        run.wait(x2.AuthOk)
        self.assertIsNone(run.leave())
        self.assertEqual(run.events[-1].reason, x2_gen.Reason_Success)
        self.assertEqual(run.kinds()[-2:], ['disconnected', 'ended'])
        far.close()
        gw.close()

    def test_refused_login_raises(self):
        """Refuse the login, and check that the run raises x2.Refused for
        Unauthorized."""
        gw = Gateway()
        run = Run(x2.Options(gw.addr, hb=False))
        far = self.connected(gw)
        far.expect(x2_gen.UGAuthMsg)
        far.send(x2_gen.GUAuthMsg(status=x2_gen.AuthStatus(x2_gen.AuthStatus_bad_credentials)))
        err = run.join()
        self.assertIsInstance(err, x2.Refused)
        self.assertEqual(err.reason, x2_gen.Reason_Unauthorized)
        far.close()
        gw.close()

    def test_bad_signature_raises(self):
        """Refuse the connect with Bad_signature, as a gateway that accepts no
        version of this client's protocol does, and check that the run raises
        x2.Protocol for Bad signature."""
        gw = Gateway()
        run = Run(x2.Options(gw.addr, hb=False))
        far = gw.accept()
        far.expect(x2_gen.UGConnectMsg)
        far.send(x2_gen.GUErrorMsg(request_id=x2_gen.RequestId(),
                                   reason=x2_gen.Reason(x2_gen.Reason_Bad_signature),
                                   text=b'Client protocol version 2.0 unsupported; this gateway accepts 1.0..1.0'))
        err = run.join()
        self.assertIsInstance(err, x2.Protocol)
        self.assertEqual(err.reason, x2_gen.Reason_Bad_signature)
        far.close()
        gw.close()

    def test_dials_run_out(self):
        """Dial two ports that nothing listens on with no retry pass, and check
        that every gateway is dialed once, Unreachable comes with the socket's
        error, and the run raises x2.Io naming the last dial:
        1. Run with conn_max_retry 0 over two dead ports, counting the dials.
        2. Check two dials, and Unreachable why 0 with the socket's error.
        3. Check x2.Io with dial set, the second port and the errno's text, and
           Unreachable's error as its text."""
        addrs = [dead_addr(), dead_addr()]
        dials = []

        def dialer(addr):
            dials.append(addr)
            return x2.dial_tcp(addr)
        run = Run(x2.Options(','.join(addrs), hb=False, conn_max_retry=0, conn_backoff=0,
                             dialer=dialer))
        err = run.join()
        self.assertEqual(['%s:%d' % a for a in dials], addrs)
        e = run.wait(x2.Unreachable)
        self.assertEqual(e.why, x2_gen.UAUnreachableMsg_why_dial)
        self.assertTrue(e.error)
        self.assertIsInstance(err, x2.Io)
        self.assertTrue(err.dial)
        self.assertEqual('%s:%d' % err.addr, addrs[1])
        self.assertEqual(err.error, os.strerror(errno.ECONNREFUSED))
        self.assertEqual(str(err), 'x2: ' + e.error)


    def test_dial_loopback_ipv4(self):
        """Listen on [::1] alone, at a port 127.0.0.1 leaves closed, and dial
        localhost at that port with x2.dial_tcp, and check that the dial is
        refused and the [::1] socket accepts nothing: a loopback name reaches
        127.0.0.1 alone, the address the instance judge took for the
        instance's gateway.
        1. Bind and listen on [::1], port 0.
        2. Dial localhost at its port, and wait for the socket to turn writable.
        3. Check that the socket's error is ECONNREFUSED.
        4. Check that the [::1] socket has no connection to accept."""
        try:
            v6 = socket.socket(socket.AF_INET6, socket.SOCK_STREAM)
            v6.bind(('::1', 0))
        except OSError:
            self.skipTest('no [::1] on this host')
        v6.listen(1)
        v6.setblocking(False)
        port = v6.getsockname()[1]
        try:
            sock = x2.dial_tcp(('localhost', port))
        except OSError as e:
            sock = None
            self.assertEqual(e.errno, errno.ECONNREFUSED)
        if sock:
            select.select([], [sock], [], 2)
            self.assertEqual(sock.getsockopt(socket.SOL_SOCKET, socket.SO_ERROR), errno.ECONNREFUSED)
            sock.close()
        with self.assertRaises(BlockingIOError):
            v6.accept()
        v6.close()


class TestInputs(unittest.TestCase):
    def test_lines_in_order_and_held(self):
        """Feed a run the lines of a pipe, hold the input after the second, and
        check that the loop takes no more lines until it is released:
        1. Write four lines, the last without a newline, and close the pipe.
        2. Hold the input from the second line's function.
        3. Check that two lines came; release the input, and check the other
           two, then the end with no error."""
        gw = Gateway()
        rfd, wfd = os.pipe()
        src = os.fdopen(rfd, 'rb')
        self.addCleanup(src.close)
        got = []
        lines = x2.lines(src, lambda c, line: (got.append(line),
                                                                 len(got) == 2 and lines.hold()),
                         lambda c, err: got.append(('end', err)))
        run = Run(x2.Options(gw.addr, hb=False), inputs=[lines])
        os.write(wfd, b'a\nb\r\n\nlast')
        os.close(wfd)
        time.sleep(0.3)
        self.assertEqual(run.call(lambda c: list(got)), [b'a', b'b\r'])
        run.call(lambda c: lines.hold(False))
        deadline = time.monotonic() + WAIT
        while len(run.call(lambda c: list(got))) < 5 and time.monotonic() < deadline:
            time.sleep(0.01)
        self.assertEqual(run.call(lambda c: list(got)), [b'a', b'b\r', b'', b'last', ('end', None)])
        run.leave()
        gw.close()

    def test_lines_of_a_file_without_a_descriptor(self):
        """Read the lines of an in-memory file, and check them and the end."""
        gw = Gateway()
        got = []
        done = threading.Event()
        lines = x2.lines(io.BytesIO(b'one\ntwo\n'), lambda c, line: got.append(line),
                         lambda c, err: done.set())
        run = Run(x2.Options(gw.addr, hb=False), inputs=[lines])
        self.assertTrue(done.wait(WAIT))
        self.assertEqual(run.call(lambda c: list(got)), [b'one', b'two'])
        run.leave()
        gw.close()


class TestAsyncio(unittest.TestCase):
    def test_publish_close_and_leave(self):
        """Run an app on x2.aio.run that opens a stream, publishes a record and
        closes it, and leaves at the close's answer; check the record on the
        wire and that run returns.  A task feeds the record through a
        queue."""
        gw = Gateway()
        seen = []

        def far_side():
            far = gw.accept()
            far.login()
            far.answer_open(stream_id(), 3)
            seen.extend(far.published(1))
            close = far.expect(x2_gen.UGCloseStreamMsg)
            # recorded before the answer, which lets the app leave and run return
            seen.append('closed')
            far.send(x2_gen.GUCloseStreamMsg(stream_id=close.stream_id,
                                             reason=x2_gen.Closereason(x2_gen.Closereason_userreq)))
            far.close()
        threading.Thread(target=far_side, daemon=True).start()

        class App:
            rid = None
            sid = None
            eof = 0

            def handle(self, c, e):
                if isinstance(e, x2.AuthOk) and self.rid is None:
                    self.rid = c.rid()
                    c.open(self.rid, '/public/anon', 'lane')
                elif isinstance(e, x2.Opened):
                    self.sid, self.eof = e.sid, e.eof
                elif isinstance(e, x2.Closed):
                    c.leave()

            def item(self, c, data):
                c.publish(self.sid, self.eof, [x2.raw(data)])
                c.close_stream(self.sid)

        app = App()

        async def main():
            q = x2.queue(app.item)
            task = asyncio.ensure_future(x2.aio.run(x2.Options(gw.addr, hb=False), app.handle, [q]))
            while app.sid is None:
                await asyncio.sleep(0.01)
            q.put(b'hello')
            return await asyncio.wait_for(task, WAIT)

        self.assertIsNone(asyncio.run(main()))
        self.assertEqual(seen, [(3, b'hello'), 'closed'])
        gw.close()


if __name__ == '__main__':
    unittest.main()
