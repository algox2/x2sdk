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
# Source: py/test/fakegw.py
#

"""A scripted gateway on a local socket, and a run of the loop on a thread, for
the tests of the client.

The gateway answers the handshake, and after that only what the test tells it
to, so each test states the exchange it checks frame by frame.  The run (Run)
starts x2.run on a thread against the gateway, keeps every event the handler
saw, and makes the test's requests on the loop through an x2.queue."""

import socket
import struct
import threading
import time

from gen import algo_gen, lib_x2prot_gen, x2_gen

import x2

_HDR = struct.Struct('<II')
_NONE = (1 << 64) - 1
WAIT = 5.0


def stream_id(stream=1, lane=2):
    """A write handle: STREAM of partition 1, written through lane LANE."""
    sid = x2_gen.StreamId()
    sid.part = 1
    sid.stream = stream
    sid.lane = lane
    return sid


def read_id(stream=1):
    """The id a read open answers with: STREAM of partition 1, no lane."""
    sid = x2_gen.StreamId()
    sid.part = 1
    sid.stream = stream
    return sid


def txn(sid, pos, datas, part=None):
    """One Txnmsg of SID at stream position POS holding DATAS as its messages."""
    payload = b''.join(x2.raw(d) for d in datas)
    return x2_gen.Txnmsg(stream_id=sid, part_seq=algo_gen.SeqType(_NONE if part is None else part),
                         stream_seq=algo_gen.SeqType(pos), lane_seq=algo_gen.SeqType(_NONE),
                         src=5, epoch=3, event_time=algo_gen.UnTime(1000),
                         seq_time=algo_gen.UnTime(2000), nmsg=len(datas), payload=payload)


def dead_addr():
    """A local host:port that nothing listens on."""
    sock = socket.socket()
    sock.bind(('127.0.0.1', 0))
    ret = '127.0.0.1:%d' % sock.getsockname()[1]
    sock.close()
    return ret


class GwConn:
    """One client connection as the scripted gateway sees it."""

    def __init__(self, sock):
        self.sock = sock
        self.rx = bytearray()

    def recv(self, timeout=WAIT):
        """The next frame the client sent, as (type, bytes)."""
        deadline = time.monotonic() + timeout
        while True:
            if len(self.rx) >= 8:
                typ, length = _HDR.unpack_from(self.rx)
                if len(self.rx) >= length:
                    frame = bytes(self.rx[:length])
                    del self.rx[:length]
                    return typ, frame
            left = deadline - time.monotonic()
            if left <= 0:
                raise AssertionError('the client sent nothing in time')
            self.sock.settimeout(left)
            chunk = self.sock.recv(1 << 16)
            if not chunk:
                raise AssertionError('the client closed the connection')
            self.rx += chunk

    def expect(self, cls, timeout=WAIT):
        """The next frame of type CLS the client sent, decoded; frames of other
        types before it are skipped."""
        while True:
            typ, frame = self.recv(timeout)
            if typ == cls.TYPE:
                return cls.decode(frame)

    def send(self, *msgs):
        buf = bytearray()
        for msg in msgs:
            one = bytearray(msg.size())
            msg.encode_into(one)
            buf += one
        self.sock.sendall(buf)

    def login(self, user=b'anon'):
        """Answer the connect and the login."""
        self.expect(x2_gen.UGConnectMsg)
        connect = x2_gen.GUConnectMsg()
        connect.signature.signature = lib_x2prot_gen.Client_Signature
        self.send(connect)
        self.expect(x2_gen.UGAuthMsg)
        self.send(x2_gen.GUAuthMsg(status=x2_gen.AuthStatus(x2_gen.AuthStatus_success),
                                   username=user))

    def answer_open(self, sid, eof, name=b'/public/anon'):
        """Answer the next open with SID at EOF, and end it.  Returns the open."""
        msg = self.expect(x2_gen.UGOpenStreamMsg)
        self.send(x2_gen.GUOpenStreamResponseMsg(request_id=msg.request_id, stream_id=sid,
                                                 end_seq=eof, name=name),
                  x2_gen.GUEndRequestMsg(request_id=msg.request_id))
        return msg

    def answer_cmd(self, fail=None, hold=False, notice=None):
        """Answer the next command as x2gw does: the stderr text FAIL for a
        failed command, or NOTICE for one that succeeded, the x2rest.Cmdstat
        footer with its status on stdout, and the end of the request with
        retcode 0.  With HOLD the command goes unanswered.  Returns the command
        line."""
        msg = self.expect(x2_gen.UGCmdMsg)
        line = bytes(msg.payload).decode()
        if not hold:
            rid = msg.request_id
            stderr = fail if fail is not None else notice
            if stderr is not None:
                self.send(x2_gen.GUCmdOutputMsg(request_id=rid, logcat=b'stderr',
                                                text=(stderr + '\n').encode()))
            footer = 'x2rest.Cmdstat  lines:0  status:%d  benign:N\n' % (0 if fail is None else 1)
            self.send(x2_gen.GUCmdOutputMsg(request_id=rid, logcat=b'stdout', text=footer.encode()),
                      x2_gen.GUEndRequestMsg(request_id=rid, text=line.encode()))
        return line

    def published(self, n):
        """The (seq, data) of the next N records the client publishes."""
        out = []
        while len(out) < n:
            msg = self.expect(x2_gen.Seqmsg)
            out.append((msg.seq.value, bytes(x2_gen.RawMsg.decode(bytes(msg.payload)).data)))
        return out

    def silent(self, cls, timeout=0.3):
        """True when the client sends no frame of type CLS within TIMEOUT."""
        try:
            self.expect(cls, timeout)
        except (AssertionError, OSError):
            return True
        return False

    def close(self):
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        self.sock.close()


class Gateway:
    """A listening socket whose connections the test answers."""

    def __init__(self):
        self.lsock = socket.socket()
        self.lsock.bind(('127.0.0.1', 0))
        self.lsock.listen(4)
        self.addr = '127.0.0.1:%d' % self.lsock.getsockname()[1]

    def accept(self, timeout=WAIT):
        self.lsock.settimeout(timeout)
        sock, _ = self.lsock.accept()
        sock.settimeout(None)
        return GwConn(sock)

    def close(self):
        self.lsock.close()


class Run:
    """A run of x2.run on a thread.  OPTS are its Options, APP, when given, a
    handler that takes each event after the run keeps it, and INPUTS more
    inputs.  EVENTS holds every event in order, and ERR what the run raised;
    DONE is set once it returned."""

    def __init__(self, opts, app=None, inputs=()):
        self.events = []
        self.cond = threading.Condition()
        self.err = None
        self.done = threading.Event()
        self.app = app
        self.q = x2.queue(lambda c, fn: fn(c))
        self.th = threading.Thread(target=self._run, args=(opts, [self.q] + list(inputs)),
                                   daemon=True)
        self.th.start()

    def _handle(self, c, e):
        with self.cond:
            self.events.append(e)
            self.cond.notify_all()
        if self.app is not None:
            self.app(c, e)

    def _run(self, opts, inputs):
        try:
            x2.run(opts, self._handle, inputs)
        except BaseException as e:
            self.err = e
        finally:
            self.done.set()
            with self.cond:
                self.cond.notify_all()

    def call(self, fn, timeout=WAIT):
        """Run FN(client) on the loop, and return what it returned."""
        out = {}
        ready = threading.Event()

        def run(c):
            try:
                out['value'] = fn(c)
            finally:
                ready.set()
        self.q.put(run)
        if not ready.wait(timeout):
            raise AssertionError('the loop ran no call in time')
        return out.get('value')

    def wait(self, pred, timeout=WAIT, start=0):
        """The first event from index START on that PRED accepts, waiting for
        it.  PRED may be an event class."""
        if isinstance(pred, type):
            cls = pred
            pred = lambda e: isinstance(e, cls)  # noqa: E731
        deadline = time.monotonic() + timeout
        i = start
        with self.cond:
            while True:
                while i < len(self.events):
                    if pred(self.events[i]):
                        return self.events[i]
                    i += 1
                left = deadline - time.monotonic()
                if left <= 0 or self.done.is_set():
                    raise AssertionError('no matching event in time: %r' % self.events)
                self.cond.wait(left)

    def kinds(self):
        """The kinds of the events so far, in order."""
        with self.cond:
            return [e.kind for e in self.events]

    def join(self, timeout=WAIT):
        """Wait for the run to return; return what it raised, or None."""
        if not self.done.wait(timeout):
            raise AssertionError('the run did not end in time')
        return self.err

    def leave(self):
        """Leave, and wait for the run to return."""
        if not self.done.is_set():
            try:
                self.call(lambda c: c.leave())
            except AssertionError:
                pass
        return self.join()
