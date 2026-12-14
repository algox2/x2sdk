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
# Source: py/test/test_x2cli.py
#

"""The x2cli library on its own, driven by calls with no socket and no clock:
the refusals that its requests return, and the dials it orders, by the rules of
the x2cli contract (txt/x2/x2cli.md)."""

import unittest

from gen import algo_gen, ams_gen, lib_x2prot_gen, x2_gen

import x2
from x2.x2cli import DIAL, HANGUP, Config, X2cli, stream_seq

_SEC = 1000000000
_PROC = 7


def rid(value):
    """The app's request id VALUE."""
    return x2_gen.RequestId(proc_id=ams_gen.ProcId(_PROC), value=value)


def frame(msg):
    buf = bytearray(msg.size())
    msg.encode_into(buf)
    return bytes(buf)


def decoded(out):
    """The gateway messages among the outputs OUT, decoded, and the orders and
    events as they are."""
    ret = []
    for o in out:
        if isinstance(o, bytes):
            typ = int.from_bytes(o[:4], 'little')
            cls = {m.TYPE: m for m in (x2_gen.UGConnectMsg, x2_gen.UGAuthMsg, x2_gen.UGOpenStreamMsg,
                                       x2_gen.Seqmsg, x2_gen.UGSyncMsg, x2_gen.UGPubcreditMsg,
                                       x2_gen.UGFetchMsg, x2_gen.UGCloseStreamMsg,
                                       x2_gen.HbMsg)}.get(typ)
            ret.append(cls.decode(o) if cls else o)
        else:
            ret.append(o)
    return ret


def write_handle():
    sid = x2_gen.StreamId()
    sid.part = 1
    sid.stream = 1
    sid.lane = 2
    return sid


class Cli:
    """An x2cli library with a clock the test moves, logged in when asked."""

    def __init__(self, **cfg):
        cfg.setdefault('hb', False)
        self.cli = X2cli(Config(proc_id=_PROC, **cfg))
        self.now = 1000 * _SEC
        self.cli.tick(self.now)

    def take(self):
        return decoded(self.cli.take())

    def tick(self, secs):
        self.now += int(secs * _SEC)
        self.cli.tick(self.now)
        return self.take()

    def login(self):
        """Start, take the dial, and answer the connect and the login."""
        self.cli.start()
        self.cli.dialed(True)
        connect = x2_gen.GUConnectMsg()
        connect.signature.signature = lib_x2prot_gen.Client_Signature
        self.cli.frame(frame(connect))
        self.cli.frame(frame(x2_gen.GUAuthMsg(status=x2_gen.AuthStatus(x2_gen.AuthStatus_success))))
        return self.take()

    def relogin(self):
        """Lose the connection, and dial and log in again.  Return the outputs
        of the login."""
        self.cli.lost()
        self.take()
        self.cli.dialed(True)
        connect = x2_gen.GUConnectMsg()
        connect.signature.signature = lib_x2prot_gen.Client_Signature
        self.cli.frame(frame(connect))
        self.cli.frame(frame(x2_gen.GUAuthMsg(status=x2_gen.AuthStatus(x2_gen.AuthStatus_success))))
        return self.take()

    def writer(self, eof=5, grant=None):
        """Open a lane writer under request 1, answered at EOF, and return its
        stream id.  GRANT, when given, is the pubcredit limit of its
        partition."""
        self.cli.open(rid(1), x2_gen.Openmode_lane, ord('A'), b'/s')
        sent = [o for o in self.take() if isinstance(o, x2_gen.UGOpenStreamMsg)]
        self.cli.frame(frame(x2_gen.GUOpenStreamResponseMsg(
            request_id=sent[0].request_id, stream_id=write_handle(), end_seq=eof, name=b'/s')))
        self.cli.frame(frame(x2_gen.GUEndRequestMsg(request_id=sent[0].request_id)))
        if grant is not None:
            part = x2_gen.StreamId()
            part.part = 1
            self.cli.frame(frame(x2_gen.GUPubcreditMsg(stream_id=part, maxbyte=grant)))
        opened = [o for o in self.take() if isinstance(o, x2_gen.UAOpenedMsg)]
        return opened[0].stream_id


class TestRefusal(unittest.TestCase):
    """A request that the x2cli library refuses returns the refusal at the
    call, and nothing of it goes out."""

    def test_before_start_and_after_the_end(self):
        """Make requests before start and after leave, and check that each is
        refused why 1 at the call, a publish naming its first record:
        1. Open before start, and check the refusal why 1.
        2. Start, log in and leave.
        3. Open, publish from seqno 4 and sync, and check that each returns why
           1, the publish with seq 4."""
        c = Cli()
        ref = c.cli.open(rid(1), x2_gen.Openmode_read, ord('A'), b'/s')
        self.assertEqual((ref.why, ref.seq), (x2_gen.Refusal_why_not_running, 0))
        self.assertIsNone(c.cli.read_pause(True))
        c.login()
        self.assertIsNone(c.cli.leave())
        out = c.take()
        self.assertIs(out[0], HANGUP)
        self.assertEqual([type(o) for o in out[1:]], [x2_gen.UADisconnectedMsg, x2_gen.UAEndedMsg])
        self.assertEqual(c.cli.open(rid(2), 0, 65, b'/s').why, x2_gen.Refusal_why_not_running)
        ref = c.cli.publish(write_handle(), 4, x2.raw(b'a'))
        self.assertEqual((ref.why, ref.seq), (x2_gen.Refusal_why_not_running, 4))
        self.assertEqual(c.cli.sync(write_handle()).why, x2_gen.Refusal_why_not_running)
        self.assertEqual(c.take(), [])

    def test_ids_and_streams(self):
        """Make requests the x2cli library refuses for their ids or their
        streams, and check each refusal:
        1. Open under an id of proc 0, and check why 6.
        2. Open under id 1 twice, and check why 5 for the second.
        3. Publish, sync and close a stream no open answered, and check why 3.
        4. Send a message the x2cli library sends itself, and check why 6."""
        c = Cli()
        c.login()
        zero = x2_gen.RequestId(value=1)
        self.assertEqual(c.cli.open(zero, 0, 65, b'/s').why, x2_gen.Refusal_why_reserved)
        self.assertIsNone(c.cli.open(rid(1), 0, 65, b'/s'))
        self.assertEqual(c.cli.open(rid(1), 0, 65, b'/s').why, x2_gen.Refusal_why_in_use)
        sid = write_handle()
        self.assertEqual(c.cli.publish(sid, 0, x2.raw(b'a')).why, x2_gen.Refusal_why_unknown)
        self.assertEqual(c.cli.sync(sid).why, x2_gen.Refusal_why_unknown)
        self.assertEqual(c.cli.close_stream(sid).why, x2_gen.Refusal_why_unknown)
        self.assertEqual(c.cli.send(frame(x2_gen.HbMsg())).why, x2_gen.Refusal_why_reserved)

    def test_writer(self):
        """Publish on a writer answered at eof 5, and check the refusals that
        name the write role's next position and the sync:
        1. Publish at seqno 6, past the next position 5, and check why 8 with
           seq 6 and nothing sent.
        2. Publish at 5, and check that it goes out.
        3. Sync twice, and check that the second is refused why 5."""
        c = Cli()
        c.login()
        sid = c.writer(eof=5)
        ref = c.cli.publish(sid, 6, x2.raw(b'a'))
        self.assertEqual((ref.why, ref.seq), (x2_gen.Refusal_why_past_next, 6))
        self.assertEqual(c.take(), [])
        self.assertIsNone(c.cli.publish(sid, 5, x2.raw(b'a')))
        self.assertEqual([o.seq.value for o in c.take()], [5])
        self.assertIsNone(c.cli.sync(sid))
        self.assertEqual(c.cli.sync(sid).why, x2_gen.Refusal_why_in_use)

    def test_pubcredit_names_the_first_record_not_sent(self):
        """Publish three records past a pubcredit grant that admits one, and
        check that the refusal names the second:
        1. Open a writer at eof 0, with a grant of 100 bytes on its partition.
        2. Publish three records of 60 bytes each from seqno 0.
        3. Check that the first went out, that the refusal is why 4 with seq 1,
           and that the count went to the gateway."""
        c = Cli()
        c.login()
        sid = c.writer(eof=0, grant=100)
        ref = c.cli.publish(sid, 0, b''.join(x2.raw(b'x' * 20) for _ in range(3)))
        self.assertEqual((ref.why, ref.seq), (x2_gen.Refusal_why_no_room, 1))
        out = c.take()
        self.assertEqual([o.seq.value for o in out if isinstance(o, x2_gen.Seqmsg)], [0])
        self.assertTrue(any(isinstance(o, x2_gen.UGPubcreditMsg) for o in out))


class TestDial(unittest.TestCase):
    """The dials the x2cli library orders: the rotation, the backoff between
    two dials of one gateway, and the retry budget."""

    def test_budget_and_backoff(self):
        """Fail every dial of two gateways with one retry pass and a backoff of
        a second, and check when each dial goes and the end:
        1. Start, and check the DIAL of gateway 0.
        2. Fail it, and check that gateway 1, never dialed, is dialed at once.
        3. Fail that too, and check Unreachable and no DIAL: gateway 0 waits a
           second from its last dial.
        4. Tick half a second, and check nothing; tick past the second, and
           check the DIAL of gateway 0.
        5. Fail it, and check that gateway 1, whose second has passed, is
           dialed at once.
        6. Fail that too, and check that the second pass spent the budget:
           Ended with Gateway unreachable, and no dial after it."""
        c = Cli(ngw=2, conn_max_retry=1, conn_backoff=_SEC)
        self.assertIsNone(c.cli.start())
        self.assertEqual(c.take(), [DIAL])
        c.cli.dialed(False)
        self.assertEqual(c.take(), [DIAL])
        c.cli.dialed(False)
        out = c.take()
        self.assertEqual([type(o) for o in out], [x2_gen.UAUnreachableMsg])
        self.assertEqual(out[0].why, x2_gen.UAUnreachableMsg_why_dial)
        self.assertEqual(c.tick(0.5), [])
        self.assertEqual(c.tick(0.6), [DIAL])
        c.cli.dialed(False)
        self.assertEqual(c.take(), [DIAL])
        c.cli.dialed(False)
        out = c.take()
        self.assertEqual([type(o) for o in out], [x2_gen.UAEndedMsg])
        self.assertEqual(out[0].reason.value, x2_gen.Reason_Gateway_unreachable)
        self.assertEqual(c.tick(5), [])

    def test_dial_deadline(self):
        """Leave a dial unanswered past conn_timeout, and check that the x2cli
        library hangs it up and dials again:
        1. Start with conn_timeout 2 s, and take the DIAL.
        2. Tick 1 s, and check nothing; tick 1.5 s more, and check HANGUP,
           Unreachable why 1 and the next DIAL."""
        c = Cli(conn_timeout=2 * _SEC)
        c.cli.start()
        self.assertEqual(c.take(), [DIAL])
        self.assertEqual(c.tick(1), [])
        out = c.tick(1.5)
        self.assertIs(out[0], HANGUP)
        self.assertEqual(out[1].why, x2_gen.UAUnreachableMsg_why_timeout)
        self.assertIs(out[2], DIAL)

    def test_login_goes_only_to_the_env_named(self):
        """Name the cluster the gateway must announce, and check that an answer
        for another cluster ends the library before the login goes out, as
        lib_x2cli ends with cluster_mismatch:
        1. Set env prod and a token, dial, and answer the connect as cluster dev.
        2. Check that the library sends no login, ends, and names dev in
           mismatch.
        3. Do it again with an answer as prod, and check that the login goes
           out."""
        for announced, login in ((b'dev', False), (b'prod', True)):
            c = Cli(token=b'tok', env='prod')
            c.cli.start()
            c.take()
            c.cli.dialed(True)
            connect = x2_gen.GUConnectMsg(clustername=announced)
            connect.signature.signature = lib_x2prot_gen.Client_Signature
            c.cli.frame(frame(connect))
            out = c.take()
            self.assertEqual(any(isinstance(o, x2_gen.UGAuthMsg) for o in out), login)
            self.assertEqual(any(isinstance(o, x2_gen.UAEndedMsg) for o in out), not login)
            self.assertEqual(c.cli.mismatch(), None if login else ('prod', 'dev'))

    def test_login_clears_the_budget(self):
        """Lose a logged-in connection with no retry pass left but the one, and
        check that the x2cli library dials again: a login clears the count.
        1. Fail the first dial with conn_max_retry 1, then log in.
        2. Lose the connection, and check Disconnected and a DIAL."""
        c = Cli(conn_max_retry=1)
        c.cli.start()
        c.take()
        c.cli.dialed(False)
        self.assertEqual(c.take()[-1], DIAL)
        c.cli.dialed(True)
        connect = x2_gen.GUConnectMsg()
        connect.signature.signature = lib_x2prot_gen.Client_Signature
        c.cli.frame(frame(connect))
        c.cli.frame(frame(x2_gen.GUAuthMsg(status=x2_gen.AuthStatus(x2_gen.AuthStatus_success))))
        c.take()
        c.cli.lost()
        out = c.take()
        self.assertIsInstance(out[0], x2_gen.UADisconnectedMsg)
        self.assertIs(out[-1], DIAL)

    def test_unavailable_login_redials(self):
        """Answer the login unavailable, and check that the x2cli library takes
        it as a lost connection, dials again within its budget, and ends
        Gateway unreachable once the budget is spent:
        1. Start with one gateway, conn_max_retry 1 and a backoff of a second.
        2. Answer the login unavailable, and check HANGUP and Disconnected, and
           no Ended.
        3. Tick past the backoff, and check the DIAL.  Answer the login
           unavailable again, and check that the pass spent the budget: Ended
           with Gateway unreachable.
        4. Do it again with a login that succeeds after the first unavailable,
           and check AuthOk."""
        def answer(c, status):
            c.cli.dialed(True)
            connect = x2_gen.GUConnectMsg()
            connect.signature.signature = lib_x2prot_gen.Client_Signature
            c.cli.frame(frame(connect))
            c.take()
            c.cli.frame(frame(x2_gen.GUAuthMsg(status=x2_gen.AuthStatus(status))))
            return c.take()
        for last in (x2_gen.AuthStatus_unavailable, x2_gen.AuthStatus_success):
            c = Cli(conn_max_retry=1, conn_backoff=_SEC)
            c.cli.start()
            self.assertEqual(c.take(), [DIAL])
            out = answer(c, x2_gen.AuthStatus_unavailable)
            self.assertIs(out[0], HANGUP)
            self.assertIsInstance(out[1], x2_gen.UADisconnectedMsg)
            self.assertFalse(any(isinstance(o, x2_gen.UAEndedMsg) for o in out))
            self.assertEqual(c.tick(1.1)[-1], DIAL)
            out = answer(c, last)
            if last == x2_gen.AuthStatus_success:
                self.assertTrue(any(isinstance(o, x2_gen.UAAuthOkMsg) for o in out))
            else:
                self.assertEqual(out[-1].reason.value, x2_gen.Reason_Gateway_unreachable)

    def test_record_timestamp_is_the_last_tick(self):
        """Publish a record, and check that its timestamp is the last tick's
        time, the x2cli library's only clock."""
        c = Cli()
        c.login()
        sid = c.writer(eof=0)
        c.tick(3)
        c.cli.publish(sid, 0, x2.raw(b'a'))
        self.assertEqual(c.take()[0].timestamp.value, c.now)


class TestResend(unittest.TestCase):
    """The sync and the close that the app still owes a stream go out again on
    a new connection, in the order the app made them, whichever role the
    gateway opens first."""

    def owed(self, held_by_close):
        """Open a lane writer under request 1 and a reader of the same stream
        under request 2, and answer both.  Sync the writer and close the stream,
        and lose the connection before either is answered.  With HELD_BY_CLOSE,
        end the writer's open too, so the owed close alone holds the write role,
        and the login reopens it under an id of the x2cli library's.  Log in
        again, and return the Cli and the gateway messages that the login sent."""
        c = Cli()
        c.login()
        sid = c.writer(eof=3)
        c.cli.open(rid(2), x2_gen.Openmode_read, ord('A'), b'/s')
        reads = [o for o in c.take() if isinstance(o, x2_gen.UGOpenStreamMsg)]
        c.cli.frame(frame(x2_gen.GUOpenStreamResponseMsg(
            request_id=reads[0].request_id, stream_id=write_handle(), end_seq=3, name=b'/s')))
        c.cli.frame(frame(x2_gen.GUEndRequestMsg(request_id=reads[0].request_id)))
        c.take()
        self.assertIsNone(c.cli.sync(sid))
        self.assertIsNone(c.cli.close_stream(sid))
        if held_by_close:
            self.assertIsNone(c.cli.close_open(rid(1)))
        c.take()
        return c, c.relogin()

    def opens(self, out):
        """The opens in OUT by role: the id of each, writes under 'write' and
        reads under 'read'."""
        ret = {}
        for o in out:
            if isinstance(o, x2_gen.UGOpenStreamMsg):
                role = 'read' if o.mode.value == x2_gen.Openmode_read else 'write'
                ret[role] = o.request_id
        return ret

    def answer(self, c, request_id):
        """Answer the open REQUEST_ID of stream /s at eof 3, and return what
        the x2cli library produced."""
        c.cli.frame(frame(x2_gen.GUOpenStreamResponseMsg(
            request_id=request_id, stream_id=write_handle(), end_seq=3, name=b'/s')))
        return c.take()

    def kinds(self, out):
        """The names of the sync and close messages among OUT, in order."""
        names = {x2_gen.UGSyncMsg: 'sync', x2_gen.UGCloseStreamMsg: 'close'}
        return [names[type(o)] for o in out if type(o) in names]

    def test_close_waits_behind_a_sync_that_waits_for_the_write_answer(self):
        """Answer the read open of a stream first, and check that the close
        goes out behind the sync at the write answer:
        1. Open a writer and a reader, sync, close, lose the connection, and
           log in again.
        2. Answer the reader's open, and check that neither the sync nor the
           close goes out: the sync waits for the write role.
        3. Answer the writer's open, and check the sync and then the close."""
        c, login = self.owed(False)
        opens = self.opens(login)
        self.assertEqual(self.kinds(login), [])
        self.assertEqual(self.kinds(self.answer(c, opens['read'])), [])
        self.assertEqual(self.kinds(self.answer(c, opens['write'])), ['sync', 'close'])

    def test_a_new_close_waits_behind_a_new_sync_that_waits(self):
        """Make the app's sync and close after the read answer, and check that
        the close goes out behind the sync at the write answer:
        1. Open a writer and a reader, lose the connection, and log in again.
        2. Answer the reader's open.
        3. Sync and close the stream, and check that neither goes out.
        4. Answer the writer's open, and check the sync and then the close."""
        c = Cli()
        c.login()
        sid = c.writer(eof=3)
        c.cli.open(rid(2), x2_gen.Openmode_read, ord('A'), b'/s')
        reads = [o for o in c.take() if isinstance(o, x2_gen.UGOpenStreamMsg)]
        self.answer(c, reads[0].request_id)
        opens = self.opens(c.relogin())
        self.assertEqual(self.kinds(self.answer(c, opens['read'])), [])
        self.assertIsNone(c.cli.sync(sid))
        self.assertIsNone(c.cli.close_stream(sid))
        self.assertEqual(self.kinds(c.take()), [])
        self.assertEqual(self.kinds(self.answer(c, opens['write'])), ['sync', 'close'])

    def test_close_goes_out_at_the_end_of_a_refused_write_reopen(self):
        """Refuse the write reopen of a stream that only its owed close holds
        through the write role, and check that the close goes out at the end:
        1. Open a writer and a reader, sync, close, end the writer's open, lose
           the connection, and log in again.
        2. Answer the reader's open, and check that neither the sync nor the
           close goes out.
        3. End the write reopen with no answer, and check that the app hears the
           sync end why role_ended and that the close goes out."""
        c, login = self.owed(True)
        opens = self.opens(login)
        self.assertEqual(sorted(opens), ['read', 'write'])
        self.assertEqual(self.kinds(self.answer(c, opens['read'])), [])
        c.cli.frame(frame(x2_gen.GUEndRequestMsg(request_id=opens['write'])))
        out = c.take()
        ends = [o for o in out if isinstance(o, x2_gen.UASyncEndMsg)]
        self.assertEqual([e.why for e in ends], [x2_gen.UASyncEndMsg_why_role_ended])
        self.assertEqual(self.kinds(out), ['close'])


class TestStreamSeq(unittest.TestCase):
    """stream_seq, the position of a record on the container a fetch names, by
    the rule of lib_x2prot's StreamSeq."""

    def test_sequenced_record_and_lane_message(self):
        """Look a sequenced record and a lane message up on each of their
        containers, and check each position:
        1. Take a record of stream 3 of partition 1, written through lane 2, at
           partition position 10, stream position 4 and lane position 7.
        2. Check 10 on the partition, 4 on the stream and 7 on the lane.
        3. Clear its partition and stream positions, as a lane message that the
           sequencer has not admitted has them, and check SEQ_NONE on the
           partition and the stream, and 7 on the lane."""
        def container(**axes):
            sid = x2_gen.StreamId()
            for name, value in axes.items():
                setattr(sid, name, value)
            return sid.value
        txn = x2_gen.Txnmsg(stream_id=x2_gen.StreamId(container(part=1, stream=3, lane=2)),
                            part_seq=algo_gen.SeqType(10), stream_seq=algo_gen.SeqType(4),
                            lane_seq=algo_gen.SeqType(7))
        part, stream, lane = container(part=1), container(part=1, stream=3), container(part=1, lane=2)
        self.assertEqual([stream_seq(txn, sid) for sid in (part, stream, lane)], [10, 4, 7])
        txn.part_seq = algo_gen.SeqType(x2.SEQ_NONE)
        txn.stream_seq = algo_gen.SeqType(x2.SEQ_NONE)
        self.assertEqual([stream_seq(txn, sid) for sid in (part, stream, lane)],
                         [x2.SEQ_NONE, x2.SEQ_NONE, 7])


if __name__ == '__main__':
    unittest.main()
