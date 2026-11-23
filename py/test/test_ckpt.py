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
# Source: py/test/test_ckpt.py
#

"""The tests of the checkpoint reader x2.Ckpt against the scripted gateway.
Each test answers the reader's opens and fetches frame by frame, and checks the
frames the reader sends back: its records, its snapshot and its cut."""

import struct
import threading
import unittest

from gen import algo_gen, x2_gen

import x2
from x2.loop import frame as _frame
from test.fakegw import WAIT, Gateway, read_id, stream_id, txn

_HDR = struct.Struct('<II')
_NONE = (1 << 64) - 1


def part_read_id(part, stream):
    """The id a read open answers with: STREAM of partition PART."""
    sid = x2_gen.StreamId()
    sid.part = part
    sid.stream = stream
    return sid


def frames_txn(sid, pos, frames, part=None):
    """One Txnmsg of SID at stream position POS holding the whole FRAMES."""
    return x2_gen.Txnmsg(stream_id=sid, part_seq=algo_gen.SeqType(_NONE if part is None else part),
                         stream_seq=algo_gen.SeqType(pos), lane_seq=algo_gen.SeqType(_NONE),
                         epoch=3, nmsg=len(frames), payload=b''.join(_frame(f) for f in frames))


class App:
    """A checkpoint reader of cut /cut/ck with state /st, the inputs INPUTS and
    the output /out, run on a thread against the gateway at ADDR.  Each input
    message's data is kept in STATE and emitted on /out.  The reader takes a
    checkpoint at the input positions TAKE_AT, and on_snap writes STATE as one
    record.  With RESET the app gives on_reset, which empties STATE.  RETRY is
    the dial passes per outage.  ERR is what the run raised, and RET what it
    returned."""

    def __init__(self, addr, inputs=('/in',), take_at=(), reset=False, retry=1):
        self.ck = x2.Ckpt('/cut/ck', '/st', list(inputs), ['/out'])
        self.take_at = take_at
        self.reset = reset
        self.state = []
        self.err = None
        self.ret = None
        self.done = threading.Event()
        opts = x2.Options(addr, hb=False, conn_backoff=0, conn_max_retry=retry)
        self.th = threading.Thread(target=self._run, args=(opts,), daemon=True)
        self.th.start()

    def on_input(self, rec):
        self.state.append(rec.data)
        self.ck.emit(x2.raw(rec.data))
        if rec.seq in self.take_at:
            self.ck.checkpoint()

    def on_snap(self):
        self.ck.publish_snap(x2.raw(b','.join(self.state)))

    def on_state(self, rec):
        self.state = rec.data.split(b',')

    def on_reset(self):
        self.state = []

    def _run(self, opts):
        try:
            self.ret = self.ck.run(opts, self.on_input, self.on_snap, self.on_state,
                                   self.on_reset if self.reset else None)
        except BaseException as e:
            self.err = e
        finally:
            self.done.set()

    def join(self):
        """Wait for the run to end; return what it raised."""
        if not self.done.wait(WAIT):
            raise AssertionError('the run did not end in time')
        return self.err


class Base(unittest.TestCase):
    """A reader logged in to the scripted gateway."""

    inputs = ('/in',)
    take_at = ()
    reset = False
    retry = 1

    def setUp(self):
        self.gw = Gateway()
        self.app = App(self.gw.addr, self.inputs, self.take_at, self.reset, self.retry)
        self.far = self.gw.accept()
        self.far.login()

    def tearDown(self):
        self.far.close()
        self.app.join()
        self.gw.close()

    def cold_start(self):
        """Refuse the resume open with No_checkpoint, as for an entry that
        holds no cut."""
        msg = self.far.expect(x2_gen.UGOpenStreamMsg)
        self.assertEqual(bytes(msg.name), b'/cut/ck/')
        self.far.send(x2_gen.GUErrorMsg(request_id=msg.request_id,
                                        reason=x2_gen.Reason(x2_gen.Reason_No_checkpoint)),
                      x2_gen.GUEndRequestMsg(request_id=msg.request_id))

    def answer(self, name, sid, eof=0):
        """Answer the next open, which must be of NAME, with SID at EOF."""
        msg = self.far.answer_open(sid, eof, name=name.encode())
        self.assertEqual(bytes(msg.name), name.encode())
        return msg

    def fold(self):
        """Take the reader from a cold start to the fold: input /in at 1,
        output /out at 2 and state /st at 3.  Returns the eof watch."""
        self.cold_start()
        self.answer('/in', read_id(1))
        self.answer('/st', read_id(3))
        self.answer('/out', stream_id(2))
        self.answer('/st', stream_id(3))
        watch = self.far.expect(x2_gen.UGWatchMsg)
        self.far.expect(x2_gen.UGFetchMsg)
        return watch

    def seqmsgs(self, n):
        """The (stream, seq, type, payload) of the next N records the reader
        publishes."""
        out = []
        while len(out) < n:
            m = self.far.expect(x2_gen.Seqmsg)
            payload = bytes(m.payload)
            out.append((m.stream_id.stream, m.seq.value, _HDR.unpack_from(payload)[0], payload))
        return out


class TestColdStart(Base):
    take_at = (0,)

    def test_take_holds_the_cut_until_the_snapshot_settles(self):
        """Start a reader on an empty cut entry, take a checkpoint at its first
        input, and check the snapshot and the cut it writes:
        1. Refuse the resume open with No_checkpoint, and answer the opens of
           the input and the state stream for read, then of the output and the
           state stream for append.
        2. Check that the reader watches the state stream's eof and fetches the
           input from 0.
        3. Deliver input 0, and check that the reader emits it on /out at 0 and
           writes SnapBegMsg (out_seq 1), SnapInMsg (input at 1), the state,
           SnapEndMsg and the map at 0..4 of /st.
        4. Check that no cut goes out before the eof watch reports the map's
           position, and that one goes out once it does, naming the input at 1
           and the state stream at 0.
        5. Drop the connection, and check that the run raises ckpt_no_reset."""
        self.cold_start()
        self.answer('/in', read_id(1))
        self.answer('/st', read_id(3))
        self.answer('/out', stream_id(2))
        self.answer('/st', stream_id(3))
        watch = self.far.expect(x2_gen.UGWatchMsg)
        self.assertEqual(bytes(watch.path), b'/st')
        fetch = self.far.expect(x2_gen.UGFetchMsg)
        self.assertEqual(fetch.beg_seq, 0)
        self.far.send(txn(read_id(1), 0, [b'a'], part=0))
        recs = self.seqmsgs(6)
        self.assertEqual([(s, q, t) for s, q, t, _ in recs],
                         [(2, 0, x2_gen.RawMsg.TYPE), (3, 0, x2_gen.SnapBegMsg.TYPE),
                          (3, 1, x2_gen.SnapInMsg.TYPE), (3, 2, x2_gen.RawMsg.TYPE),
                          (3, 3, x2_gen.SnapEndMsg.TYPE), (3, 4, x2_gen.KeyedMsg.TYPE)])
        self.assertEqual(x2_gen.SnapBegMsg.decode(recs[1][3]).out_seq.value, 1)
        self.assertEqual(x2_gen.SnapInMsg.decode(recs[2][3]).seq.value, 1)
        self.assertTrue(self.far.silent(x2_gen.UGCutMsg))
        self.far.send(x2_gen.GUEofMsg(request_id=watch.request_id, stream_id=read_id(3),
                                      eof_level=algo_gen.SeqType(5)))
        cut = self.far.expect(x2_gen.UGCutMsg)
        comp = bytes(cut.comp)
        rows = [x2_gen.Cutcomp.decode(comp[i:i + 24]) for i in range(0, len(comp), 24)]
        self.assertEqual([(r.stream_id.value, r.seq.value, r.part_seq.value) for r in rows],
                         [(read_id(1).value, 1, 1), (read_id(3).value, 0, _NONE)])
        self.far.close()
        err = self.app.join()
        self.assertIsInstance(err, x2.CkptError)
        self.assertEqual(err.tag, 'ckpt_no_reset')


class TestResume(Base):
    take_at = (5,)

    def test_resume_restores_the_snapshot_and_reads_from_the_cut(self):
        """Resume a reader from a cut, and check that it restores the snapshot
        and reads on from where the cut says:
        1. Answer the resume open with the input at 5 and the state stream at 0.
        2. Answer the opens for read, and check that the reader fetches the
           snapshot from the state stream at 0.
        3. Deliver a snapshot run of SnapBegMsg (out_seq 7), SnapInMsg (input
           at 5), the state, SnapEndMsg and the map, and check that the reader
           aborts the fetch and opens the output and the state for append.
        4. Check that the input fetch starts at 5, and that input 5 is emitted
           on /out at 7 after the restored state.
        5. Check that the checkpoint input 5 takes opens its run at 5 of /st,
           two past the restored SnapEndMsg, and names /out at 8."""
        msg = self.far.expect(x2_gen.UGOpenStreamMsg)
        self.far.send(x2_gen.GUOpenStreamResponseMsg(request_id=msg.request_id, stream_id=read_id(1),
                                                     beg_seq=5, part_beg_seq=5),
                      x2_gen.GUOpenStreamResponseMsg(request_id=msg.request_id, stream_id=read_id(3),
                                                     beg_seq=0, part_beg_seq=_NONE),
                      x2_gen.GUEndRequestMsg(request_id=msg.request_id))
        self.answer('/in', read_id(1), eof=6)
        self.answer('/st', read_id(3), eof=5)
        snap = self.far.expect(x2_gen.UGFetchMsg)
        self.assertEqual(snap.beg_seq, 0)
        run = [x2_gen.SnapBegMsg(out_seq=algo_gen.SeqType(7)),
               x2_gen.SnapInMsg(stream_id=read_id(1), seq=algo_gen.SeqType(5)),
               x2.raw(b'a,b'), x2_gen.SnapEndMsg(), x2_gen.KeyedMsg(key=b'offset')]
        self.far.send(frames_txn(read_id(3), 0, run))
        self.far.expect(x2_gen.UGEndRequestMsg)
        self.answer('/out', stream_id(2), eof=7)
        self.answer('/st', stream_id(3), eof=5)
        fetch = self.far.expect(x2_gen.UGFetchMsg)
        self.assertEqual(fetch.beg_seq, 5)
        self.far.send(txn(read_id(1), 5, [b'c'], part=5))
        recs = self.seqmsgs(2)
        self.assertEqual([(s, q) for s, q, _, _ in recs], [(2, 7), (3, 5)])
        self.assertEqual(x2_gen.SnapBegMsg.decode(recs[1][3]).out_seq.value, 8)
        self.assertEqual(self.app.state, [b'a', b'b', b'c'])


class TestStop(Base):
    take_at = (0,)
    reset = True

    def test_stop_waits_for_the_held_cut(self):
        """Stop a reader that holds a cut, and check that it sends the cut and
        syncs before it leaves:
        1. Take a checkpoint at input 0, and ask the reader to stop.
        2. Check that it sends no sync while the cut waits for the eof watch.
        3. Report the map settled, and check that the cut goes out, then a sync
           of /out and of /st.
        4. Answer the cut and both syncs, and check that run returns."""
        watch = self.fold()
        self.far.send(txn(read_id(1), 0, [b'a'], part=0))
        self.seqmsgs(6)
        self.app.ck.stop()
        self.assertTrue(self.far.silent(x2_gen.UGSyncMsg))
        self.assertFalse(self.app.done.is_set())
        self.far.send(x2_gen.GUEofMsg(request_id=watch.request_id, stream_id=read_id(3),
                                      eof_level=algo_gen.SeqType(5)))
        cut = self.far.expect(x2_gen.UGCutMsg)
        syncs = [self.far.expect(x2_gen.UGSyncMsg) for _ in range(2)]
        self.far.send(x2_gen.GUEndRequestMsg(request_id=cut.request_id),
                      *[x2_gen.GUSyncMsg(stream_id=m.stream_id, eof=1) for m in syncs])
        self.assertIsNone(self.app.join())

    def test_stop_in_an_outage_leaves_at_once(self):
        """Stop a reader that holds a cut while its connection is down, and
        check that run returns at once with no error."""
        self.fold()
        self.far.send(txn(read_id(1), 0, [b'a'], part=0))
        self.seqmsgs(6)
        self.far.close()
        self.app.ck.stop()
        self.assertIsNone(self.app.join())
        self.assertFalse(self.app.ck.connected)

    def test_stop_in_an_outage_after_the_cut_leaves_at_once(self):
        """Stop a reader whose cut went out unanswered before the connection
        dropped, and check that run returns at once with no error:
        1. Take a checkpoint at input 0, and settle the map so the cut goes out.
        2. Drop the connection before the cut is answered, and ask for a stop.
        3. Check that run returns with no error."""
        watch = self.fold()
        self.far.send(txn(read_id(1), 0, [b'a'], part=0))
        self.seqmsgs(6)
        self.far.send(x2_gen.GUEofMsg(request_id=watch.request_id, stream_id=read_id(3),
                                      eof_level=algo_gen.SeqType(5)))
        self.far.expect(x2_gen.UGCutMsg)
        self.far.close()
        self.app.ck.stop()
        self.assertIsNone(self.app.join())


class TestRedial(unittest.TestCase):
    def test_a_drop_before_the_first_login_redials(self):
        """Drop a reader's connection before it logs in, and check that a
        reader with no on_reset dials again and starts its resume."""
        gw = Gateway()
        app = App(gw.addr, retry=3)
        far = gw.accept()
        far.expect(x2_gen.UGConnectMsg)
        far.close()
        far = gw.accept()
        far.login()
        msg = far.expect(x2_gen.UGOpenStreamMsg)
        self.assertEqual(bytes(msg.name), b'/cut/ck/')
        far.close()
        err = app.join()
        self.assertEqual(err.tag, 'ckpt_no_reset')
        gw.close()


class TestRefusal(Base):
    inputs = ('/a', '/b')

    def test_inputs_on_two_partitions_are_refused(self):
        """Give the reader two inputs on two partitions, and check that the run
        raises ckpt_input_part once the resolve has both ids."""
        self.cold_start()
        self.answer('/a', part_read_id(1, 1))
        self.answer('/b', part_read_id(2, 1))
        self.answer('/st', read_id(3))
        err = self.app.join()
        self.assertIsInstance(err, x2.CkptError)
        self.assertEqual(err.tag, 'ckpt_input_part')


class TestCall(unittest.TestCase):
    def test_calls_outside_their_callback_raise(self):
        """Call checkpoint and emit outside on_input, and publish_snap outside
        on_snap, and check that each raises its CkptError."""
        ck = x2.Ckpt('/cut/ck', '/st', ['/in'], ['/out'])
        calls = [(ck.checkpoint, 'ckpt_take_outside_input'),
                 (lambda: ck.emit(x2.raw(b'a')), 'ckpt_emit_outside_input'),
                 (lambda: ck.publish_snap(x2.raw(b'a')), 'ckpt_snap_outside_snap')]
        for call, tag in calls:
            with self.assertRaises(x2.CkptError) as cm:
                call()
            self.assertEqual(cm.exception.tag, tag)


if __name__ == '__main__':
    unittest.main()
