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
# Source: py/x2/ckpt.py
#

"""The checkpoint reader: a reader that resumes from the cut its last checkpoint
recorded, reads its inputs into a state, emits records on its outputs, and
takes a new checkpoint at positions the input determines.

Ckpt is lib_x2cli's checkpoint sequence (cpp/lib_x2cli/ckpt.cpp), and each
method's comment names the lib_x2cli function it stands for.  The x2cli
contract leaves checkpoints to the layer above open, read and write, so Ckpt is
a type that runs in the loop beside the app (txt/rule/sdk.md).  It makes every
request through the Client and learns every answer from the events, and it is
the app's handler: the app supplies the callbacks on_input, on_snap, on_state
and on_reset, which pyx2's ckpt_run takes too.

The sequence runs as five phases, each ending when the gateway answers the step
it waits for:
resume  -- the open of <cut>/ collects the components the cut names
resolve -- each input and the state stream is opened for read, to learn its id
snap    -- the snapshot is fetched and handed to on_state up to its terminator
write   -- each output and the state stream is opened for append
fold    -- the input is handed to on_input, and a checkpoint is taken when the
           app or an x2.SnapReqMsg asks

Every position the reader writes follows from its input.  An output record goes
at the reader's own count of what it emitted there, and a snapshot goes on the
state stream at the count the restored snapshot left.  So a restart that reads
the input again writes each record where it was, and the gateway drops the
repeats.  A lost connection ends the session's book: the reader lets go of its
opens and fetches, on_reset empties the app's state, and the next login resumes
from the cut, as a restart does.

The reader holds one cut entry, one state stream, and the inputs and outputs it
was made with.  Its inputs ride one partition, and every fetch reads at the
acklevel the cluster promises.  It is never a member of a shared cut, a hot-warm
twin or a shadow, and on_snap writes the whole state in one call.
"""

import copy
import signal
import threading

from gen import algo_gen, x2_gen

from . import events as ev
from .error import CkptError
from .events import msg_type as _type
from .inputs import Queue
from .loop import fetch_flags, frame as _frame, run as loop_run
from .x2cli import metric_id_q
from .x2cli import SEQ_NONE, log_of, stream_seq

# The phases of the sequence (lib_x2cli.Ckptphase).
_RESUME = 'resume'
_RESOLVE = 'resolve'
_SNAP = 'snap'
_WRITE = 'write'
_FOLD = 'fold'

# The key of the map record, the cut's components that the state stream keeps
# behind each snapshot (x2::CutMapKey).
_MAP_KEY = b'offset'

class _Stream:
    """A stream the reader declared (lib_x2cli.FCkptstream): an input, an
    output or the state stream.  NAME is the path it was declared by.  SID is
    the stripped id an open answered, None until then.  RESUME is where an input
    is read from and where the cursor of an output or the state stream starts,
    and PART_RESUME the lowest partition position the stream still needs.  INCUT
    says the cut names the stream, NEXT is the write cursor, and WOPEN says the
    append open answered.  FETCH_RID names an input's fetch.  FRONTIER is the
    source stamp of an output's next record as (epoch, eof), and STAMP_SENT the
    last one the session heard."""

    __slots__ = ('name', 'sid', 'resume', 'part_resume', 'incut', 'next', 'wopen',
                 'fetch_rid', 'frontier', 'stamp_sent')

    def __init__(self, name):
        self.name = name
        self.clear()

    def clear(self):
        """Forget what a session taught: the id, the positions and the
        frontier.  The name stays."""
        self.sid = None
        self.resume = 0
        self.part_resume = 0
        self.incut = False
        self.next = 0
        self.wopen = False
        self.fetch_rid = None
        self.frontier = (0, 0)
        self.stamp_sent = (0, 0)


class Ckpt:
    """A checkpoint reader of the cut entry CUT, which writes its snapshots on
    the stream STATE, reads the streams INPUTS and emits on the streams OUTPUTS.
    LOG, when given, is called as LOG(tag, attrs) for each event lib_x2cli logs,
    TAG being lib_x2cli's name (ckpt_resume, ckpt_take and the rest) and ATTRS a
    list of (key, value).  N_STATE_DROP counts the state records that arrived
    after the snapshot ended, and N_REFUSED the cuts the writer refused.

    Call run, and from the callbacks emit, publish_snap and checkpoint.  STREAM
    names the input whose record on_input holds.  N_LOGIN counts the logins of
    the run, and CONNECTED says a session is up."""

    def __init__(self, cut, state, inputs, outputs, log=None):
        self.cut = cut
        self.log = log
        self.state = _Stream(state)
        self.ins = [_Stream(name) for name in inputs]
        self.outs = [_Stream(name) for name in outputs]
        self.streams = [self.state] + self.ins + self.outs
        self.stream = None
        self.n_state_drop = 0
        self.n_refused = 0
        self.failed = False
        self.sig_stop = False
        self.leaving = False
        self.acklevel = 0
        self.n_login = 0
        self.connected = False
        self.on_input = None
        self.on_snap = None
        self.on_state = None
        self.on_reset = None
        self._c = None
        self._stop_q = Queue(self._on_stop)
        self._clear_book()

    # ------------------------------------------------------------------
    # the app's calls

    def run(self, opts, on_input, on_snap, on_state, on_reset=None, inputs=()):
        """Run the reader with OPTS (x2.Options) until stop, SIGTERM or SIGINT
        stops it, and return then.  A run on the main thread takes both signals
        for the length of the run, and a run on another thread stops by stop
        alone.  ON_INPUT(rec) takes each input message, as an x2.Rec, and
        may emit and take a checkpoint.  ON_SNAP() writes the state with
        publish_snap.  ON_STATE(rec) takes each state record of the restored
        snapshot.  ON_RESET() empties the state at the start of every resume;
        without it a lost connection ends the run with CkptError, and a restart
        resumes from the cut.  INPUTS are more inputs of the loop (x2.lines,
        x2.queue).

        A stop takes no checkpoint.  It waits for a cut taken before it to go
        out, syncs every stream the reader writes, and leaves once every sync
        ended.  A callback that raises ends the run with its exception, and the
        reader takes no further checkpoint.  The run asks for no pubcredit,
        because an emit has no way to wait for room."""
        self.on_input = on_input
        self.on_snap = on_snap
        self.on_state = on_state
        self.on_reset = on_reset
        opts = copy.copy(opts)
        opts.pubcredit = False

        def on_signal(signum, frame):
            # a signal handler interrupts the loop's thread, so it takes no lock
            # of the queue there: another thread puts the item
            threading.Thread(target=self.stop, daemon=True).start()

        main = threading.current_thread() is threading.main_thread()
        sigs = (signal.SIGTERM, signal.SIGINT) if main else ()
        old = {sig: signal.signal(sig, on_signal) for sig in sigs}
        try:
            ret = loop_run(opts, self._handle, [self._stop_q] + list(inputs))
        finally:
            # a handler that Python did not install reads as None, and SIG_DFL
            # is the closest Python can put back
            for sig in sigs:
                signal.signal(sig, signal.SIG_DFL if old[sig] is None else old[sig])
        return ret

    def stop(self):
        """Ask the run to stop, from any thread, as SIGTERM does.  It never
        blocks."""
        self._stop_q.put(signal.SIGTERM)

    def emit(self, msg, out=0):
        """Append MSG, one whole frame or a generated message, to output OUT,
        an index into the outputs, at the next position the reader has reached
        there (CkptEmit).  A call outside on_input ends the run with CkptError,
        since the input determines where each output record goes.  A source
        stamp goes ahead of the record when the frontier on the output's
        partition moved."""
        o = self.outs[out]
        if not self.in_input:
            self._refuse('ckpt_emit_outside_input',
                         [('comment', 'an output record goes at a position the input determines: '
                                      'call emit from on_input')])
        if self.phase == _FOLD:
            if o.frontier != o.stamp_sent:
                o.stamp_sent = o.frontier
                stamp = x2_gen.EpochEof(epoch=o.frontier[0], eof=o.frontier[1])
                self._c.send(x2_gen.UGStampMsg(part_id=x2_gen.StreamId(log_of(o.sid)),
                                               source_stamp=stamp))
            self._publish(o, msg)

    def publish_snap(self, msg):
        """Append MSG, one whole frame or a generated message, to the snapshot
        being written (CkptPublishSnap).  Call it from on_snap, once per state
        record; a call outside on_snap ends the run with CkptError."""
        if not self.in_snap:
            self._refuse('ckpt_snap_outside_snap',
                         [('comment', 'a state record belongs to a snapshot: call publish_snap '
                                      'from on_snap')])
        if self.phase == _FOLD:
            self._publish(self.state, msg)

    def checkpoint(self):
        """Take a checkpoint now, at the position of the input on_input holds
        (CkptNow).  A call outside on_input ends the run with CkptError, since a
        snapshot at a moment the input does not determine lands where a replay
        writes other records.  A call while the reader cannot take one, a failed
        or a stopping reader's, takes nothing."""
        if not self.in_input:
            self._refuse('ckpt_take_outside_input',
                         [('comment', 'a snapshot on a shared state stream is taken at an input '
                                      'position: call checkpoint from on_input')])
        if self.phase == _FOLD and not self.failed and not self.leaving:
            self._take()

    # ------------------------------------------------------------------
    # the events

    def _handle(self, c, e):
        """The loop's handler: route event E to the step of the sequence that
        waits for it."""
        self._c = c
        if isinstance(e, ev.AuthOk):
            self.acklevel = e.acklevel
            self.n_login += 1
            self.connected = True
            self._begin(c)
        elif isinstance(e, ev.Disconnected):
            self.connected = False
            self._lost(c)
        elif isinstance(e, ev.Opened):
            self._opened(c, e)
        elif isinstance(e, ev.OpenEnd):
            self._open_end(c, e)
        elif isinstance(e, ev.GwError):
            self._error(c, e)
        elif isinstance(e, ev.Records):
            self._records(c, e)
        elif isinstance(e, ev.GwMsg):
            self._gw_msg(c, e)
        elif isinstance(e, ev.SyncEnd):
            self.syncs.discard(e.sid)
            self._leave_maybe(c)
        elif isinstance(e, ev.Rejected):
            self._ack(e)

    def _on_stop(self, c, signum):
        """SIGTERM, SIGINT or stop (CkptOnTerminate and ckpt_sig_check_Step): ask for the
        stop, which waits for a held cut while a session is up."""
        self._c = c
        self.sig_stop = True
        self._stop_maybe(c)

    # ------------------------------------------------------------------
    # resume and resolve

    def _clear_book(self):
        """Empty what a session taught (CkptClearBook): the components, the
        positions and ids, the fetches, opens and seals in flight, and each
        output's frontier."""
        self.phase = None
        self.comps = []          # (sid, seq, part_seq) the cut names
        self.snapouts = {}       # output sid -> the position SnapOutMsg gave
        self.cut_req = set()     # the rids of the cuts sent and not answered
        self.opens = []          # the rids of this session's opens
        self.pending = None      # the stream whose open is out
        self.pending_rid = None
        self.resume_rid = None
        self.snap_rid = None
        self.snap_from = None    # the sid the snapshot is fetched from
        self.snap_beg = 0
        self.settle_level = 0
        self.seal_wait = None    # (comp, state_end) of the oldest held cut
        self.seal_next = None    # the newest held cut after it
        self.watch_rid = None
        self.syncs = set()
        self.in_input = False
        self.in_snap = False
        for s in self.streams:
            s.clear()

    def _begin(self, c):
        """Start a resume at the login (CkptBegin): empty the book, have the app
        empty its state, and open the cut entry with a trailing slash, which
        asks for the streams the cut names and where each stands."""
        if self.leaving:
            c.leave()
        else:
            self._clear_book()
            if self.on_reset is not None:
                self.on_reset()
            self.phase = _RESUME
            self.resume_rid = self._open(c, self.cut + '/')

    def _lost(self, c):
        """The connection went.  A reader that is leaving, or asked to stop,
        leaves at once, since a held cut goes out only on a session.  One that
        logged in and cannot empty its state ends the run (CkptLost).  Any other
        lets go of its opens and fetches, so the x2cli library reopens none of
        them, and resumes from the cut at the next login: one that never logged
        in holds no state to empty.  The cuts and syncs sent on the session get
        no answer, so the reader stops waiting for them."""
        self.cut_req = set()
        self.syncs = set()
        if self.leaving or self.sig_stop:
            self.leaving = True
            c.leave()
        elif self.on_reset is None and self.n_login > 0:
            self._refuse('ckpt_no_reset',
                         [('phase', self.phase or ''),
                          ('comment', 'the app gives no on_reset, so it cannot resume in place; '
                                      'restart it to resume from the cut')])
        else:
            for rid in [s.fetch_rid for s in self.ins if s.fetch_rid is not None] + \
                    ([self.snap_rid] if self.phase == _SNAP else []):
                c.abort(rid)
            for rid in self.opens:
                c.close_open(rid)
            self.opens = []
            self.phase = None

    def _open(self, c, name, mode='read'):
        """Open NAME in MODE under a new request id, and return the id."""
        rid = c.rid()
        refusal = c.open(rid, name, mode)
        if refusal is not None:
            self._refuse('ckpt_error', [('stream', name), ('refusal', refusal)])
        self.opens.append(rid)
        return rid

    def _stream_open(self, c, s, mode):
        """Open stream S in MODE, and record that its answer is the one owed
        (CkptSendStreamOpen).  One open is out at a time."""
        self.pending = s
        self.pending_rid = self._open(c, s.name, mode)

    def _opened(self, c, e):
        """An open answered one stream (CkptOpenResponse).  In the resume phase
        it is a cut component.  In the resolve and write phases it answers the
        open that is out."""
        if self.phase == _RESUME and e.rid == self.resume_rid:
            self.comps.append((e.sid, e.beg, e.part_beg))
        elif self.pending is not None and e.rid == self.pending_rid:
            self._open_response(c, e)

    def _open_response(self, c, e):
        """The open of the pending stream answered E (CkptOpenResponse).  A read
        open pairs the stream with the cut's component by id, which gives an
        input its resume position.  An output's append open seeds its cursor
        from the restored snapshot.  The state stream's seeds it from the
        snapshot the resume restored, or from the stream's end when the snapshot
        came from another stream, and starts the eof watch that settles the
        cuts."""
        s = self.pending
        self.pending = None
        comp = self._find_comp(e.sid) if self.phase == _RESOLVE else None
        s.sid = e.sid
        s.part_resume = comp[2] if comp is not None else e.part_beg
        if self.phase == _RESOLVE:
            s.resume = comp[1] if comp is not None else 0
            s.incut = comp is not None
            self._resolve_next(c)
        else:
            if s is self.state:
                foreign = not s.incut and self.snap_from is not None
                s.next = e.eof if foreign else s.resume
                self.watch_rid = c.rid()
                c.send(x2_gen.UGWatchMsg(request_id=c.request_id(self.watch_rid),
                                         verb=x2_gen.Watchverb(x2_gen.Watchverb_add),
                                         watchtype=x2_gen.Watchtype(x2_gen.Watchtype_eof),
                                         acklevel=self.acklevel, path=s.name.encode()))
            else:
                s.resume = self.snapouts.get(e.sid, s.resume)
                s.next = s.resume
            s.wopen = True
            self._open_next(c)

    def _open_end(self, c, e):
        """An open ended (CkptEndRequest).  The end of the resume open says the
        whole cut has arrived.  A cold start's refused resume open ends after
        the resolve has begun, which the phase test lets pass.  The end of the
        pending open before any answer means its name selects no stream."""
        if self.phase == _RESUME and e.rid == self.resume_rid:
            self._begin_resolve(c)
        elif self.pending is not None and e.rid == self.pending_rid:
            self._refuse('ckpt_error', [('stream', self.pending.name),
                                        ('text', 'the open answered no stream')])

    def _begin_resolve(self, c):
        """Enter the resolve phase (CkptBeginResolve)."""
        self.phase = _RESOLVE
        self._resolve_next(c)

    def _resolve_next(self, c):
        """Open the next input, then the state stream, for read
        (CkptResolveNext), or leave the resolve phase when each holds an id."""
        nxt = next((s for s in self.ins if s.sid is None), None)
        if nxt is None and self.state.sid is None:
            nxt = self.state
        if nxt is not None:
            self._stream_open(c, nxt, 'read')
        else:
            self._end_resolve(c)

    def _find_id(self, sid):
        """The declaration standing on SID, or None (CkptFindId)."""
        return next((s for s in self.streams if s.sid is not None and s.sid == sid), None)

    def _find_comp(self, sid):
        """The cut's component standing on SID, or None (CkptFindComp)."""
        return next((comp for comp in self.comps if comp[0] == sid), None)

    def _one_part(self):
        """True when every input rides one partition (CkptOnePartQ)."""
        return len({log_of(s.sid) for s in self.ins}) <= 1

    def _end_resolve(self, c):
        """Leave the resolve phase (CkptEndResolve): fetch the snapshot from the
        state stream when the cut names it, or from the one stream the cut names
        that no declaration stands on, which is a twin's state stream.  A cut
        that names several such streams and not the reader's is refused, and so
        is a reader whose inputs ride several partitions."""
        others = [comp for comp in self.comps if self._find_id(comp[0]) is None]
        own = self.state.incut
        from_other = not own and len(others) == 1
        none = not own and len(others) > 1
        for comp in others:
            if not from_other:
                self._log('ckpt_skip', [('stream_id', comp[0]), ('seq', comp[1])])
        if not self._one_part():
            self._refuse('ckpt_input_part',
                         [('cut', self.cut),
                          ('comment', 'every input of a checkpointing reader rides one partition; '
                                      'create the inputs with -parent naming one partition')])
        elif own:
            self._begin_snap(c, self.state.sid, self.state.resume)
        elif from_other:
            self._log('ckpt_state_other', [('stream_id', others[0][0]), ('seq', others[0][1]),
                                           ('state', self.state.name)])
            self._begin_snap(c, others[0][0], others[0][1])
        elif none:
            self._refuse('ckpt_no_state',
                         [('cut', self.cut), ('state', self.state.name),
                          ('n_undeclared', len(others)),
                          ('comment', 'the cut names several streams this client does not '
                                      'declare, and not its state stream')])
        else:
            self._open_for_write(c)

    # ------------------------------------------------------------------
    # snap and write

    def _begin_snap(self, c, sid, seq):
        """Enter the snap phase, and fetch the snapshot from SID at SEQ with no
        end (CkptBeginSnap).  The run's x2.SnapEndMsg ends the fetch."""
        self.phase = _SNAP
        self.snap_from = sid
        self.snap_rid = c.rid()
        c.fetch(self.snap_rid, sid, seq, ev.TAIL, fetch_flags(acklevel=self.acklevel))

    def _snap_records(self, c, e):
        """A record of the snapshot (CkptRecord in the snap phase).  The library's
        records give the output cursors and the input positions of the take, and
        each record between them goes to on_state.  The terminator ends the
        fetch and begins the write phase, and what follows it in the record is
        the next take, which the restore leaves alone."""
        own = self.snap_from == self.state.sid
        first = self.outs[0] if self.outs else None
        for rec in e.messages(self.snap_from):
            typ = _type(rec.payload) if self.phase == _SNAP else 0
            if typ == x2_gen.SnapBegMsg.TYPE:
                if first is not None:
                    first.resume = x2_gen.SnapBegMsg.decode(rec.payload).out_seq.value
            elif typ == x2_gen.SnapOutMsg.TYPE:
                m = x2_gen.SnapOutMsg.decode(rec.payload)
                self.snapouts[m.stream_id.value] = m.seq.value
            elif typ == x2_gen.SnapInMsg.TYPE:
                self._snap_in_check(x2_gen.SnapInMsg.decode(rec.payload))
            elif typ == x2_gen.SnapEndMsg.TYPE:
                # the map sits one past the terminator, so the cursor starts two past it
                if own:
                    self.state.resume = rec.seq + 2
                c.abort(self.snap_rid)
                self._open_for_write(c)
            elif self.phase == _SNAP:
                self._call(self.on_state, rec)

    def _snap_in_check(self, m):
        """Refuse a snapshot taken at input positions other than the ones the
        cut resumes from (CkptSnapInCheck): another writer's records hold the
        positions of this reader's snapshot."""
        s = self._find_id(m.stream_id.value)
        if s is not None and s in self.ins and s.incut and s.resume != m.seq.value:
            self._refuse('ckpt_snap_foreign',
                         [('stream', s.name), ('cut_seq', s.resume), ('snap_seq', m.seq.value),
                          ('comment', 'the cut names a snapshot taken at other input positions, '
                                      'which another writer\'s records hold; reset the state '
                                      'stream with the cut entry')])

    def _open_for_write(self, c):
        """Enter the write phase (CkptOpenForWrite)."""
        self.phase = _WRITE
        self._open_next(c)

    def _open_next(self, c):
        """Open the next output, then the state stream, for append (CkptOpenNext),
        or begin the fold when each is open.  Two declarations on one stream
        stop the reader here, the first moment every declaration holds an id."""
        nxt = next((s for s in self.outs if not s.wopen), None)
        if nxt is None and not self.state.wopen:
            nxt = self.state
        dup = None
        if nxt is None:
            dup = next((s for s in self.streams if self._find_id(s.sid) not in (None, s)), None)
        if nxt is not None:
            self._stream_open(c, nxt, 'append')
        elif dup is not None:
            self._refuse('ckpt_dup_stream', [('stream', dup.name),
                                             ('same_as', self._find_id(dup.sid).name),
                                             ('stream_id', dup.sid)])
        else:
            self._begin_fold(c)

    # ------------------------------------------------------------------
    # fold

    def _begin_fold(self, c):
        """Begin the fold (CkptBeginFold): fetch each input from its resume
        position to the live tail."""
        self.phase = _FOLD
        for s in self.ins:
            self._log('ckpt_resume', [('stream', s.name), ('seq', s.resume)])
            s.fetch_rid = c.rid()
            c.fetch(s.fetch_rid, s.sid, s.resume, ev.TAIL, fetch_flags(acklevel=self.acklevel))
        self._stop_maybe(c)

    def _records(self, c, e):
        """A fetched record (CkptRecord): the snapshot in the snap phase, and
        input in the fold.  A state record that arrives after the snapshot
        ended is dropped and counted."""
        inp = next((s for s in self.ins if s.fetch_rid is not None and s.fetch_rid == e.rid), None)
        if e.rid is not None and e.rid == self.snap_rid:
            if self.phase == _SNAP:
                self._snap_records(c, e)
            else:
                self.n_state_drop += 1
        elif inp is not None and self.phase == _FOLD:
            self._fold_record(e, inp)

    def _fold_record(self, e, inp):
        """A record of input INP.  Each output's frontier moves past the record
        on the output's partition (CkptAdvanceFrontier).  Each message then
        moves the input's resume past it, so a checkpoint inside on_input is
        exact, and goes to on_input; an x2.SnapReqMsg takes a checkpoint at its
        position instead."""
        txn = x2_gen.Txnmsg.decode(e.txn)
        span = max(1, txn.nmsg)
        for o in self.outs:
            pos = stream_seq(txn, log_of(o.sid))
            if pos != SEQ_NONE:
                o.frontier = max(o.frontier, (txn.epoch, pos + span))
        for rec in e.messages(inp.sid):
            if rec.part_seq != SEQ_NONE:
                inp.part_resume = rec.part_seq + 1
            inp.resume = rec.seq + 1
            self.in_input = True
            try:
                if _type(rec.payload) == x2_gen.SnapReqMsg.TYPE:
                    self.checkpoint()
                else:
                    self.stream = inp.name
                    self._call(self.on_input, rec)
            finally:
                self.in_input = False

    def _call(self, fn, *args):
        """Call the app's callback FN with ARGS.  One that raises fails the
        sequence (CkptFail) and ends the run with its exception."""
        try:
            fn(*args)
        except BaseException:
            self.failed = True
            raise

    def _publish(self, s, msg):
        """Publish MSG on stream S at its write cursor, and move the cursor
        (PublishSeqmsg at Postincr)."""
        refusal = self._c.publish(s.sid, s.next, _frame(msg))
        if refusal is not None:
            self._refuse('ckpt_reject', [('stream', s.name), ('seq', s.next), ('refusal', refusal)])
        s.next += 1

    def _part_floor(self, s):
        """The lowest position the checkpoint still needs on the partition of
        S (CkptPartFloor)."""
        floors = [i.part_resume for i in self.ins if log_of(i.sid) == log_of(s.sid)]
        return min([s.part_resume] + floors)

    def _build_comp(self):
        """The cut's components as the bytes of x2.Cutcomp rows, sorted by
        stream id (CkptBuildComp): each input at its resume position and its
        partition's floor, and the state stream at the snapshot just begun,
        with the partition axis left for the committer."""
        rows = []
        for s in sorted(self.ins + [self.state], key=lambda s: s.sid):
            state = s is self.state
            seq = self.snap_beg if state else s.resume
            part = SEQ_NONE if state else self._part_floor(s)
            rows.append(_frame(x2_gen.Cutcomp(stream_id=x2_gen.StreamId(s.sid),
                                              seq=algo_gen.SeqType(seq),
                                              part_seq=algo_gen.SeqType(part))))
        return b''.join(rows)

    def _take(self):
        """Take a checkpoint (CkptTake): open the snapshot run with x2.SnapBegMsg,
        name each further output's cursor in an x2.SnapOutMsg and each input's
        position in an x2.SnapInMsg, build the cut, let on_snap write the state,
        and close the run (CkptSnapClose)."""
        st = self.state
        first = self.outs[0] if self.outs else None
        self.snap_beg = st.next
        out_seq = first.next if first is not None else 0
        self._publish(st, x2_gen.SnapBegMsg(out_seq=algo_gen.SeqType(out_seq)))
        for o in self.outs[1:]:
            self._publish(st, x2_gen.SnapOutMsg(stream_id=x2_gen.StreamId(o.sid),
                                                seq=algo_gen.SeqType(o.next)))
        for s in self.ins:
            self._publish(st, x2_gen.SnapInMsg(stream_id=x2_gen.StreamId(s.sid),
                                               seq=algo_gen.SeqType(s.resume)))
        comp = self._build_comp()
        self.in_snap = True
        try:
            self._call(self.on_snap)
        except BaseException:
            self._log('ckpt_abandon', [('run_beg', self.snap_beg)])
            raise
        finally:
            self.in_snap = False
        self._snap_close(comp)
        self._log('ckpt_take', [('run_beg', self.snap_beg), ('out_seq', out_seq)])

    def _snap_close(self, comp):
        """Close the snapshot run (CkptSnapClose): publish x2.SnapEndMsg and the
        map right behind it, and hold the cut COMP until the snapshot settles
        (CkptSealHold)."""
        st = self.state
        self._publish(st, x2_gen.SnapEndMsg())
        state_end = st.next
        self._publish(st, x2_gen.KeyedMsg(key=_MAP_KEY, payload=ev.raw(comp)))
        if self.seal_wait is None:
            self.seal_wait = (comp, state_end)
        else:
            self.seal_next = (comp, state_end)
        self._seal_settle()

    def _seal_settle(self):
        """Send the newest held cut whose snapshot the eof watch reported
        settled, and drop the held cuts it supersedes (CkptSealSettle).  The
        oldest waits in seal_wait and each later one replaces seal_next, so a
        reader that takes faster than the cluster settles still gets a cut
        through once per settlement."""
        nxt = self.seal_next is not None and self.seal_next[1] <= self.settle_level
        wait = not nxt and self.seal_wait is not None and self.seal_wait[1] <= self.settle_level
        if nxt or wait:
            self._send_cut(self.seal_next if nxt else self.seal_wait)
            self.seal_wait = None if nxt else self.seal_next
            self.seal_next = None

    def _send_cut(self, seal):
        """Point the cut entry at the cut SEAL holds, with x2.UGCutMsg
        (CkptSendCut)."""
        c = self._c
        rid = c.rid()
        self.cut_req.add(rid)
        c.send(x2_gen.UGCutMsg(request_id=c.request_id(rid),
                               entry=algo_gen.Smallstr100(ch=self.cut.encode()), comp=seal[0]))

    # ------------------------------------------------------------------
    # answers and the stop

    def _gw_msg(self, c, e):
        """A gateway message the x2cli library passes through: an eof report on
        the state stream's watch raises the settled level (CkptEof), and the end
        of a cut request says the cut landed (CkptEndRequest)."""
        typ = _type(e.msg)
        if typ == x2_gen.GUEofMsg.TYPE:
            m = x2_gen.GUEofMsg.decode(e.msg)
            if self.watch_rid is not None and m.request_id.value == self.watch_rid:
                self.settle_level = max(self.settle_level, m.eof_level.value)
                self._seal_settle()
                self._stop_maybe(c)
        elif typ == x2_gen.GUEndRequestMsg.TYPE:
            m = x2_gen.GUEndRequestMsg.decode(e.msg)
            self.cut_req.discard(m.request_id.value)
            self._leave_maybe(c)

    def _error(self, c, e):
        """A gateway error (CkptError).  Reason No_checkpoint on the resume open
        is a cold start: the entry holds no cut, so every input reads from its
        beginning.  A refused cut is logged and counted, since it only leaves
        the replay of a restart longer.  Every other error ends the run."""
        if self.phase == _RESUME and e.rid == self.resume_rid and \
                e.reason == x2_gen.Reason_No_checkpoint:
            self._log('ckpt_cold_start', [('cut', self.cut)])
            self._begin_resolve(c)
        elif e.reason == x2_gen.Reason_Stream_held:
            state = self.pending is self.state
            self._refuse('ckpt_stream_held',
                         [('stream', self.pending.name if self.pending is not None else ''),
                          ('comment', 'another process writes this state stream; give each '
                                      'process one of its own' if state
                           else 'another process holds this stream')])
        elif metric_id_q(e.rid):
            # a refusal of a client metric's definition, live or retired, is no part of the
            # checkpoint: it ends nothing
            pass
        elif e.rid is not None and e.rid in self.cut_req:
            self.cut_req.discard(e.rid)
            self.n_refused += 1
            self._log('ckpt_refused', [('cut', self.cut), ('reason', e.reason), ('text', e.text)])
            self._leave_maybe(c)
        else:
            self._refuse('ckpt_error', [('reason', e.reason), ('text', e.text)])

    def _ack(self, e):
        """A refused publish (CkptAck).  A duplicate seqno is a record that
        already landed, and any other refusal ends the run."""
        if e.reason not in (x2_gen.Reason_Success, x2_gen.Reason_Duplicate_seqno):
            self._refuse('ckpt_reject', [('seq', e.beg), ('reason', e.reason)])

    def _stop_maybe(self, c):
        """Begin leaving once a stop was asked for and no cut is held on a live
        session: sync every stream the reader writes.  A reader with no
        connection leaves at once."""
        if self.sig_stop and not self.leaving and (self.seal_wait is None or not self.connected):
            self.leaving = True
            if self.phase is not None:
                for s in self.outs + [self.state]:
                    if s.wopen and c.sync(s.sid) is None:
                        self.syncs.add(s.sid)
            self._leave_maybe(c)

    def _leave_maybe(self, c):
        """Leave once the stop's syncs ended and every cut sent was answered."""
        if self.leaving and not self.syncs and not self.cut_req:
            c.leave()

    def _log(self, tag, attrs):
        """Hand lib_x2cli's log line TAG with ATTRS to the app's log."""
        if self.log is not None:
            self.log(tag, attrs)

    def _refuse(self, tag, attrs):
        """End the run over a checkpoint the reader must not take or restore
        (CkptRefuse): fail the sequence and raise CkptError naming TAG and
        ATTRS."""
        self.failed = True
        text = tag + ''.join('  %s:%s' % (k, v) for k, v in attrs)
        raise CkptError(text, tag=tag)
