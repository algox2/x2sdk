#!/usr/bin/env python3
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
# Target: pyx2 (so) -- Python extension module: an X2 client built on lib_x2cli
# Exceptions: yes
# Source: py/pyx2bench.py
#

"""The x2bench worker on pyx2, the Python client over lib_x2cli, which a flow
with impl:py runs.  It speaks the C++ worker's protocol on the command stream
(cpp/x2bench/worker.cpp), which txt/rule/x2bench.md describes under "The worker
protocol and its impls".

pyx2's readers and writers carry what the Rust and Go workers count by hand: a
writer's acks and lost acks and its waits inside the publishes, and a reader's
position.  A follow reader reads from the eof its ready line named, across every
batch.  A paced reader extends its read by each step its pace releases, so the
gateway delivers at the pace.

A native-api userproc connects over the shm pair that x2sup names in the -proc
argument it appends, and ends at the SIGTERM that stops a userproc.  Any other
worker connects over the gateways of -gw under its policy, or else to -datagw,
and ends when its standard input closes.  pyx2.so comes from PYTHONPATH, or else
from the tree's lib/."""

import math
import os
import random
import select
import signal
import sys
import time

from gen import x2_gen

from algo_lib import Tuple, double, keyval, untime
from lib_ams import Lathist
import x2tool

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'lib'))
import pyx2  # noqa: E402

# the longest command-stream line, a quarter of the default maxpayload
LINE_MAX = 16384
# the messages one writer sends per visit when the open names no run
RUN_DEFAULT = 100
# the debt a paced schedule may carry
PACE_DEBT = 0.010
# the gateway's deadline for answering an acked publish, in seconds, as x2gw
# reads it (lib_x2prot::CmdDeadline)
try:
    ACK_DEADLINE = float(os.environ.get('X2CMDDEADLINE', '')) or 10.0
except ValueError:
    ACK_DEADLINE = 10.0
# The layout of x2.TrafMsg and x2.RawMsg, and the header of x2.Txnmsg, from
# their codecs.  The worker packs and unpacks the struct itself, since the
# codec's objects cost a microsecond a message, as much as everything else the
# worker does with one.
TRAFMSG = x2_gen._S_TrafMsg
RAWMSG = x2_gen._S_RawMsg
TXNMSG = x2_gen._S_Txnmsg


def take(reader):
    """Return the next batch of records READER holds, or None when it holds none
    yet or its read ended."""
    try:
        ret = reader.next_batch(0)
    except pyx2.Timeout:
        ret = None
    return ret


class Pace:
    """A pace as the open names it, the phase of its shape and the deadline of
    its next message, in seconds on the worker's clock.  A pace whose rate is 0
    holds nothing back."""

    def __init__(self, tup=None):
        tup = tup or Tuple()
        for name in ('rate', 'period', 'duty', 'quiet', 'decay', 'peak'):
            setattr(self, name, float(tup.get(name) or 0))
        self.shape = tup.get('shape') or 'steady'
        self.restart(0.0)

    def restart(self, now):
        """Start the shape's cycle and the schedule at NOW (RestartPace)."""
        self.bursting = False
        self.burst_beg = self.phase_beg = self.phase_end = self.next = now

    def phase(self, now):
        """How far NOW sits into the onoff period."""
        return (now - self.phase_beg) % self.period if self.period > 0 else 0.0

    def interval(self, now):
        """The seconds until the pace next allows a message, drawn at NOW
        (NextInterval).  A draw is uniform in (0, 1]."""
        quiet_rate = self.quiet * self.rate
        secs = 1.0 / max(self.rate, 1e-9)
        if self.shape == 'poisson':
            secs = -math.log(1 - random.random()) / max(self.rate, 1e-9)
        elif self.shape == 'onoff':
            phase = self.phase(now)
            if phase < self.duty * self.period:
                secs = 1.0 / max(self.peak, 1e-9)
            elif quiet_rate > 0:
                secs = 1.0 / quiet_rate
            else:
                secs = max(self.period - phase, 1e-9)
        elif self.shape == 'opra':
            if now >= self.phase_end:
                self.bursting = not self.bursting
                if self.bursting:
                    self.burst_beg = now
                    self.phase_end = now + max(self.period * self.duty, 1e-6) * (1.5 - random.random())
                else:
                    gap = max(self.period * (1.0 - self.duty), 1e-6)
                    self.phase_end = now - math.log(1 - random.random()) * gap
            span = self.phase_end - self.burst_beg
            progress = min((now - self.burst_beg) / span, 1.0) if span > 0 else 1.0
            if self.bursting:
                secs = 1.0 / max(self.peak * (1.0 - (1.0 - self.decay) * progress), 1e-9)
            elif quiet_rate > 0:
                secs = 1.0 / quiet_rate
            else:
                secs = max(self.phase_end - now, 1e-9)
        return secs

    def silent(self, now):
        """True when NOW sits in a phase whose quiet floor is zero, which promises
        silence (PaceSilentQ)."""
        floor0 = self.rate > 0 and self.quiet * self.rate <= 0
        if self.shape == 'onoff':
            return floor0 and self.phase(now) >= self.duty * self.period
        return self.shape == 'opra' and floor0 and not self.bursting and now < self.phase_end

    def ahead(self, now):
        """True when the pace holds the next message past NOW (PaceFullQ)."""
        return self.rate > 0 and self.next > now

    def advance(self, now):
        """Move the deadline past the message just released: from the last
        deadline, so the wake latency never adds to the interval, or from NOW
        past a debt of PACE_DEBT (PaceNextDeadline)."""
        base = now if self.next + PACE_DEBT < now else self.next
        self.next = base + self.interval(now)

    def forfeit(self, now):
        """Forfeit the message a passed deadline owed while NOW sits in a silent
        phase, and move the deadline to the phase's end (PaceForfeitSilent)."""
        if self.next <= now and self.silent(now):
            self.next = now + self.interval(now)


class Traf:
    """One stream of the current open, and what it moves in the current batch:
    the messages to move, those released so far (all at the begin, one per read
    of a relay, or one per step of a paced reader's pace), and those moved and
    their bytes.  A live read is timed."""

    def __init__(self, name, write, pace):
        self.name = name
        self.write = write
        self.pace = pace
        self.writer = None
        self.reader = None
        self.ranged = False
        self.fetch_end = 0
        self.eof = None
        self.nseq = 0
        self.max = self.rel = self.tot = self.bytes = self.beg = 0
        self.live = False


class Worker:
    """The worker's state, run by the loop in main()."""

    def __init__(self, cmd, c):
        self.wname = cmd.str('wname', 'x2bench-0-0')
        self.attach = cmd.str('attach', 'sock')
        self.acklevel = cmd.int('acklevel', 1)
        self.ack = cmd.bool('ack')
        self.c = c
        self.epoch = time.monotonic()
        # the reader starts at the eof the writer's sync answers, so no
        # directive sequenced after the hello can pass it by
        cmd_stream = cmd.str('cmd_stream', '/public/perfcmd')
        self.bus_writer = c.write(cmd_stream, mode='lane')
        self.bus_reader = c.read('%s@%d..' % (cmd_stream, self.bus_writer.flush()), acklevel=1)
        self.part = ''
        self.open_gen = ''
        self.msg_size = 0
        self.run = RUN_DEFAULT
        self.record = b''
        self.trafs = []
        self.outputs = []
        self.echo = False
        self.rr = 0
        self.batch = None
        self.lat = Lathist('lat-x2bench')
        self.held = None
        self.next_status = 5.0
        self.fatal = False
        # the acks of the current writers counted lost at the deadline, the
        # answers counted when the wait last moved, and when the wait ends
        self.ack_written_off = 0
        self.ack_answered = 0
        self.ack_wait = 0.0

    def now(self):
        """The seconds since the worker started, the clock its paces run on."""
        return time.monotonic() - self.epoch

    def bus(self, line):
        """Publish LINE on the command stream."""
        self.bus_writer.publish(line)

    def bus_add(self, line, head, frag):
        """Return LINE with FRAG added; a LINE that would grow past LINE_MAX goes
        out first marked more:Y, and starts again from HEAD (BusLineAdd)."""
        if len(line) > len(head) and len(line) + len(frag) > LINE_MAX:
            self.bus(line + keyval('more', 'Y'))
            line = head
        return line + frag

    def fail_line(self, reason, text):
        """Publish the worker's first refusal as a fatal line, so the orchestrator
        ends the run naming it."""
        if not self.fatal:
            self.fatal = True
            self.bus('%s fatal%s%s' % (self.wname, keyval('reason', reason), keyval('text', text)))

    def writers(self):
        """The writers of the open."""
        return [t.writer for t in self.trafs if t.writer is not None]

    def open_set(self, tup):
        """Replace the worker's streams with the set the open TUP names: close
        every stream it held, and open the named ones (OpenSet).  A writer's eof
        comes from a sync with nothing published, and a reader's from an empty
        read, which leaves the stream free for the read each batch opens.  Then
        publish ready with each stream's eof (MaybeReady)."""
        self.batch = None
        for t in self.trafs:
            for h in (t.writer, t.reader):
                if h is not None:
                    h.close()
        self.trafs = []
        self.outputs = []
        self.ack_written_off = 0
        self.open_gen = tup.get('gen')
        self.msg_size = int(tup.get('msg_size') or 0)
        self.run = int(tup.get('run') or RUN_DEFAULT)
        reads = any(k == 'istream' for k, _ in tup.attrs)
        self.echo = reads and any(k == 'ostream' for k, _ in tup.attrs)
        payload = bytes(ord('a') + i % 26 for i in range(self.msg_size))
        self.record = RAWMSG.pack(x2_gen.RawMsg.TYPE, RAWMSG.size + len(payload)) + payload
        for k, v in tup.attrs:
            write = k == 'ostream'
            if (write or k == 'istream') and all(t.name != v for t in self.trafs):
                t = Traf(v, write, Pace(tup) if write != reads else Pace())
                if write:
                    t.writer = self.c.write(v, mode='lane', ack=self.ack)
                    self.outputs.append(t)
                else:
                    t.reader = self.c.read(v + '@eof..eof')
                self.trafs.append(t)
        head = '%s ready%s' % (self.wname, keyval('gen', self.open_gen))
        line = head
        for t in self.trafs:
            if t.writer is not None:
                t.eof = t.writer.flush()
            else:
                t.eof = next(iter(t.reader.wait_open().values()), None)
                t.reader.close()
                t.reader = None
            if t.eof is not None:
                line = self.bus_add(line, head, '%s  eof:%d' % (keyval('stream', t.name), t.eof))
        self.bus(line)

    def end_read(self, t):
        """Close the read of reader T.  A range read that counted its whole range
        waits for its end first: a read closed before its end leaves the stream
        held until the gateway ends it, and the next read of the stream would be
        refused."""
        if t.reader is not None and t.ranged:
            while t.reader.next_batch(10) is not None:
                pass
        if t.reader is not None:
            t.reader.close()
        t.reader = None

    def open_read(self, t, beg, end):
        """Open reader T at position BEG, to END or following when END is None.
        A paced reader opens an empty range, which release extends by each step
        the pace releases, so the gateway delivers at the pace, as the C++
        worker's fetches make it."""
        self.end_read(t)
        if t.pace.rate > 0:
            t.reader = self.c.read('%s@%d..%d' % (t.name, beg, beg), acklevel=self.acklevel)
            t.reader.wait_open()
            t.fetch_end = beg
        else:
            t.reader = self.c.read('%s@%d..%s' % (t.name, beg, '' if end is None else end), acklevel=self.acklevel)
        t.ranged = end is not None

    def start_batch(self, tup):
        """Begin the batch the begin TUP names (StartBatch): wmsgs per write
        stream, rmsgs per follow read, and the range of every other read.  A
        relay's outputs share its reads in turn."""
        writers = self.writers()
        self.batch = {'no': int(tup.get('batch') or 0), 'tbeg': time.time_ns(), 'lat_nneg': 0,
                      'nack': sum(w.nack for w in writers), 'nlost': sum(w.nlost for w in writers),
                      'nreject': sum(w.nreject for w in writers),
                      'wait_credit': sum(w.wait_credit for w in writers),
                      'wait_out': sum(w.wait_out for w in writers)}
        # a message that arrived after the last batch's report belongs to no
        # batch, so the window the report closes starts empty
        self.lat.snapshot()
        now = self.now()
        for t in self.trafs:
            t.tot = t.bytes = 0
            t.live = not t.write
            t.max = int(tup.get('wmsgs' if t.write else 'rmsgs') or 0)
            t.pace.restart(now)
        cur = None
        for k, v in tup.attrs:
            if k == 'istream':
                cur = next((t for t in self.trafs if t.name == v), None)
            elif k == 'beg' and cur is not None:
                cur.beg = int(v)
            elif k == 'end' and cur is not None:
                # a range is read by a reader of its own
                cur.max = int(v) - cur.beg
                cur.live = False
                self.open_read(cur, cur.beg, int(v))
        # a follow reader reads from the eof its ready line named, across every batch
        for t in self.trafs:
            if t.live and (t.reader is None or t.ranged):
                self.open_read(t, t.eof, None)
        nread = sum(t.max for t in self.trafs if not t.write)
        for k, t in enumerate(self.outputs):
            if self.echo:
                t.max = nread // len(self.outputs) + (1 if k < nread % len(self.outputs) else 0)
        self.rr = 0
        for t in self.trafs:
            t.rel = 0 if (self.echo if t.write else t.pace.rate > 0) else t.max
            self.release(t, now)
        self.maybe_report()

    def release(self, t, now):
        """Release what paced reader T's pace owes by NOW, one message per passed
        deadline, and extend its read by it (FetchPaced)."""
        if not t.write and t.pace.rate > 0 and t.reader is not None and t.tot >= t.rel:
            t.pace.forfeit(now)
            owe = 0
            while t.rel + owe < t.max and not t.pace.ahead(now):
                t.pace.advance(now)
                owe += 1
            if owe > 0:
                t.rel += owe
                t.fetch_end += owe
                t.reader.extend(t.fetch_end)

    def publish(self, t, now):
        """Publish one message of writer T: a TrafMsg stamped with its send time,
        holding the record of the current payload (PubOne)."""
        head = TRAFMSG.pack(x2_gen.TrafMsg.TYPE, TRAFMSG.size + len(self.record), 0, 0, t.nseq,
                            t.bytes + self.msg_size, time.time_ns(), 0, 0, 0)
        t.writer.publish_msg(head + self.record)
        t.nseq += 1
        t.tot += 1
        t.bytes += self.msg_size
        if t.pace.rate > 0:
            t.pace.advance(now)

    def pump(self):
        """Take one pass of the writers (WorkerOutflow): a writer with a released
        message sends up to a run of them while its pace allows, and syncs once
        it sent its count, unless acks confirm each publish.  Return whether any
        message went out."""
        now = self.now()
        sent = False
        for t in self.trafs:
            if t.write and t.tot < t.rel:
                t.pace.forfeit(now)
                n = 0
                while n < self.run and t.tot < t.rel and not t.pace.ahead(now):
                    self.publish(t, now)
                    n += 1
                sent = sent or n > 0
                if t.tot >= t.max and not self.ack:
                    t.writer.flush()
        self.maybe_report()
        return sent

    def read(self, t):
        """Count the records reader T has received and its batch has released,
        and time each at the live edge (OnTrafRecord).  A message stamped later
        than it arrived came from a host whose clock runs ahead: it is timed at
        zero, and counted.  Each message counts its share of the header of the
        record that carried it.  Return whether any was counted."""
        counted = False
        while t.tot < t.rel:
            batch = take(t.reader)
            if batch is None or len(batch) == 0:
                break
            now = time.time_ns()
            for rec in batch:
                msg = rec.msg
                if t.live and len(msg) >= TRAFMSG.size:
                    sent = TRAFMSG.unpack_from(msg)[6]
                    self.batch['lat_nneg'] += sent > now
                    self.lat.record(max(now - sent, 0))
                self.count(t, len(msg) + TXNMSG.size // max(rec.nmsg, 1))
                counted = True
        return counted

    def count(self, t, nbyte):
        """Count one message of NBYTE bytes that reader T read, and release one
        write of a relay onto its outputs in turn (CountSubMsg)."""
        t.tot += 1
        t.bytes += nbyte
        if self.echo and self.outputs:
            self.outputs[self.rr % len(self.outputs)].rel += 1
            self.rr += 1

    def maybe_report(self):
        """Report the batch once every traf moved its count and every acked
        publish was answered (MaybeEmitReport).  Closing the histogram's window
        freezes its summary, and a batch that timed nothing reports none.

        A publish whose connection dropped is never answered, and pyx2 settles
        the owed acks of the control connection's drop alone, while a placement
        connection carries publishes too.  So a batch that owes nothing but acks
        waits at most the gateway's answer deadline plus 5 s from its last
        answer, and then counts what is still owed as lost (AckWaitTimeout).
        The acks written off that way stay owed in pyx2, so later batches owe
        only what exceeds them."""
        writers = self.writers()
        now = self.now()
        counted = all(t.tot >= t.max for t in self.trafs)
        owed = max(sum(w.npending for w in writers) - self.ack_written_off, 0)
        answered = sum(w.nack + w.nreject + w.nlost for w in writers)
        if not counted or not owed or answered != self.ack_answered:
            self.ack_answered = answered
            self.ack_wait = now + ACK_DEADLINE + 5.0
        lost = owed if counted and now >= self.ack_wait else 0
        moved = counted and owed == lost
        if self.batch is not None and moved:
            self.ack_written_off += lost
            if lost:
                print('x2bench.ack_lost' + keyval('batch', str(self.batch['no'])) + '  n_ack_lost:%d' % lost +
                      keyval('comment', "no answer within the gateway's deadline: the connection these publishes went out on dropped"),
                      flush=True)
            b = self.batch
            self.batch = None
            wall = time.time_ns()
            pub = [t for t in self.trafs if t.write]
            sub = [t for t in self.trafs if not t.write]
            role = 'echo' if self.echo else 'pub' if pub else 'sub'
            line = '%s report.x2bench' % self.wname
            line += keyval('role', role) + keyval('time', untime(wall))
            line += keyval('elapsed', double((wall - b['tbeg']) / 1e9))
            line += '  pub_msgs:%d  pub_bytes:%d' % (sum(t.tot for t in pub), sum(t.bytes for t in pub))
            line += '  sub_msgs:%d  sub_bytes:%d' % (sum(t.tot for t in sub), sum(t.bytes for t in sub))
            line += '  batch:%d' % b['no'] + keyval('tbeg', untime(b['tbeg'])) + keyval('attach', self.attach)
            # a rejected publish counts, with the first reason, as the C++
            # worker's In_GUAckMsg counts one, so the orchestrator's reject gate
            # ends the run on it
            line += '  n_reject:%d' % (sum(w.nreject for w in writers) - b['nreject'])
            reason = next((w.reason for w in writers if w.reason), '')
            if reason:
                line += keyval('reason', reason)
            line += '  n_ack:%d  n_ack_lost:%d' % (sum(w.nack for w in writers) - b['nack'],
                                                    sum(w.nlost for w in writers) - b['nlost'] + lost)
            # each writer's mean wait this batch, as the C++ worker reports it
            if writers:
                line += keyval('wait_credit', double((sum(w.wait_credit for w in writers) - b['wait_credit']) / len(writers)))
                line += keyval('wait_out', double((sum(w.wait_out for w in writers) - b['wait_out']) / len(writers)))
            ntimed = self.lat.n_sample
            self.lat.snapshot()
            if ntimed > 0:
                lat = self.lat.report()
                line += '  lat_nmsg:%d' % ntimed
                line += keyval('lat_p50_usec', double(lat.p50_usec)) + keyval('lat_p99_usec', double(lat.p99_usec))
                line += keyval('lat_p999_usec', double(lat.p999_usec)) + keyval('lat_max_usec', double(lat.max_usec))
            line += '  lat_nneg:%d' % b['lat_nneg']
            self.bus(line)

    def on_bus_line(self, line):
        """Act on one command-stream LINE addressed to this worker; a directive's
        leading chunks wait for its last (WorkerOnBusLine)."""
        tup = Tuple.read(line)
        if tup.get('wname') not in (self.wname, '%'):
            return
        if tup.get('more') == 'Y':
            self.part += ''.join(keyval(k, v) for k, v in tup.attrs if k != 'more')
            return
        whole = Tuple.read(line + self.part)
        self.part = ''
        wait = (int(whole.get('start') or 0) - time.time_ns()) / 1e9
        if whole.head == 'begin' and wait > 0:
            self.held = (self.now() + wait, whole)
        elif whole.head == 'begin':
            self.start_batch(whole)
        elif whole.head == 'open':
            self.open_set(whole)

    def tick(self):
        """Run the timers: the status line every 5 seconds (WorkerStatusStep),
        and a held begin whose instant came (BeginFire)."""
        now = self.now()
        if now >= self.next_status:
            self.next_status = now + 5.0
            self.bus('%s status  pub_msgs:%d  sub_msgs:%d' % (
                self.wname, sum(t.tot for t in self.trafs if t.write), sum(t.tot for t in self.trafs if not t.write)))
        if self.held is not None and now >= self.held[0]:
            whole = self.held[1]
            self.held = None
            self.start_batch(whole)

    def step(self):
        """Take every command-stream line that arrived, then move traffic.
        Return whether the pass did any work."""
        busy = False
        while True:
            batch = take(self.bus_reader)
            if batch is None or len(batch) == 0:
                break
            for rec in batch:
                self.on_bus_line(rec.data.decode('utf-8', 'replace').rstrip('\n'))
            busy = True
        self.tick()
        if self.batch is not None:
            busy = self.pump() or busy
            for t in self.trafs:
                if not t.write and t.reader is not None:
                    busy = self.read(t) or busy
                    # a paced reader that read what its pace released asks for
                    # the next step (FetchEnd)
                    self.release(t, self.now())
        return busy


class Stop(Exception):
    """x2sup's SIGTERM, raised out of whatever the worker is doing."""


def stop_on_signal(*_):
    """Handle SIGTERM: ignore every later SIGTERM, then raise Stop, which ends
    the worker's loop.  x2sup may send a second SIGTERM while the worker closes
    its connection, and a handler still armed would raise Stop again, out of
    main and past the loop's end line."""
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    raise Stop()


def main():
    """Connect, say hello, and run the worker until it is stopped.  Return the
    exit code."""
    cmd = x2tool.parse(sys.argv[1:], ['wname', 'cmd_stream', 'gw', 'datagw', 'attach', 'pubcredit', 'ack',
                                      'acklevel', 'netproto', 'proc', 'user', 'r', 'hbtimeout'])
    if cmd.str('netproto', 'x2') != 'x2':
        print('pyx2bench: only the C++ x2bench speaks a facade protocol', file=sys.stderr)
        return 1
    # the roster and its policy, as the C++ worker takes them, so under home each
    # stream goes through the gateway on the node that appends it
    proc = cmd.str('proc', '')
    # a local worker logs in as the orchestrator's principal, from -user or -r
    gw = cmd.str('gw', '') or cmd.str('datagw', '')
    cred = x2tool.token(cmd, gw)
    c = pyx2.Connector(gw=gw, token=cred.token, proc=proc, retry=3,
                       pubcredit=cmd.bool_or('pubcredit', True), hb=True,
                       hbtimeout=cmd.int('hbtimeout', 0))
    w = Worker(cmd, c)
    w.bus('%s hello' % w.wname)
    stdin = [] if proc else [sys.stdin.fileno()]
    # x2sup stops a userproc with SIGTERM, which ends the loop as the C++
    # worker's handler ends its main loop.  The handler raises, so the signal
    # ends any wait inside pyx2 too: each wait checks for a signal every slice
    # and returns the handler's exception.
    signal.signal(signal.SIGTERM, stop_on_signal)
    try:
        while True:
            try:
                busy = w.step()
            except pyx2.Error as e:
                # a refused open or a rejected publish ends the run, which the
                # orchestrator learns from the fatal line
                w.fail_line('refused', str(e))
                busy = False
            if stdin and select.select(stdin, [], [], 0)[0] and not os.read(stdin[0], 4096):
                break
            c.poll(0 if busy else 0.001)
    except Stop:
        pass
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    c.close()
    # say why the loop ended, as the C++ worker does
    print('x2bench.loop_end  watch_stdin:%s  exit_code:0' % ('Y' if stdin else 'N'), flush=True)
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (pyx2.Error, x2tool.ToolError) as e:
        print('pyx2bench:', e, file=sys.stderr)
        sys.exit(1)
