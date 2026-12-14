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
# Source: py/x2/loop.py
#

"""The loop that runs the x2cli library, the connection, the clock and the app.

The loop is a standard event loop.  One thread waits for the next input: bytes
from the gateway, room to write to it, the timer, or an item of an input that
the app registered.  It handles each input to completion before it takes the
next one.  Handling a gateway frame means calling the x2cli library with it and
then calling the app's handler with each event that the call made, in order.
Handling an item means calling the app's function for its input, which may make
requests through the Client, and then calling the handler with the events those
requests made.  So the app sees every event before the loop takes another
input, and a request it makes after an event comes after that event in the x2cli
library's order too.  A handler runs to completion and never blocks: a
handler that waits holds back the heartbeat and every other input.

The loop holds the transport, the clock and the inputs.  Where a fetch got to,
which streams are held and how many dials failed are the x2cli library's, and
the app keeps its own state, such as a producer's next seqno, in plain fields
that only its handlers touch.

run(opts, handler, inputs) runs the loop on the calling thread and returns when
the x2cli library ends: normally when the app left, and with the end reason as
an exception otherwise (x2.error).  An exception that a handler or an input
function raises ends the run, which leaves the x2cli library and raises it.
x2.aio.run is the same loop on asyncio.
"""

import collections
import errno
import os
import selectors
import socket
import struct
import threading
import time

from gen import ams_gen, x2_gen

from . import events as ev
from .error import Refused, end_error
from .x2cli import DIAL, HANGUP, Config, X2cli

# How often the loop tells the x2cli library the time, in seconds.
TICK = 0.1
# The bytes of unsent gateway frames past which the loop takes no item of an
# input, so a producer that publishes per item waits for the socket.
SENDBUF = 4 << 20
# The bytes one read of the connection asks for.
_CHUNK = 1 << 20
# The largest frame the gateway may send.
_MAXFRAME = 100 << 20
# The items the loop takes in one pass before it looks at the connection again.
_ITEMS_PER_PASS = 64
# A frame's header: its type and its length, both u32.
_HDR = struct.Struct('<II')
_HDR_LEN = _HDR.size

# The mode names Client.open takes, the names of the x2 Openmode values.
MODES = {'read': x2_gen.Openmode_read, 'lane': x2_gen.Openmode_lane,
         'append': x2_gen.Openmode_append, 'held': x2_gen.Openmode_held,
         'standby': x2_gen.Openmode_standby}


def endpoint(gw):
    """The (host, port) gateways that GW names, a comma list of host:port or a
    list of them, in order.  Raises x2.Refused for a name that is no
    host:port."""
    if not gw:
        raise Refused('no gateway address')
    names = gw.split(',') if isinstance(gw, str) else list(gw)
    ret = []
    try:
        for one in names:
            host, _, port = one.strip().rpartition(':')
            ret.append((host or '127.0.0.1', int(port)))
    except ValueError as e:
        raise Refused('bad gateway address %s: %s' % (gw, e))
    return ret


def err_text(e):
    """The text of the socket error E as lib_x2cli prints it: the errno's text
    as strerror spells it, a timeout for a dial that ran out of time, and the
    empty string for none."""
    ret = ''
    if isinstance(e, (TimeoutError, socket.timeout)):
        ret = os.strerror(errno.ETIMEDOUT)
    elif isinstance(e, OSError) and e.errno:
        ret = os.strerror(e.errno)
    elif e is not None:
        ret = str(e)
    return ret


def dial_tcp(addr):
    """A socket that is connecting to the gateway at ADDR, a (host, port) pair,
    without waiting: the loop learns the outcome when the socket turns
    writable.  It raises OSError for a dial that fails at once.  The host
    resolves over IPv4 alone, as lib_x2cli resolves it, so a loopback name
    (localhost, or an empty host) reaches 127.0.0.1, the address the instance
    judge took for the instance's gateway, and never an [::1] socket another
    account may bind."""
    host, port = addr
    info = socket.getaddrinfo(host or None, port, family=socket.AF_INET, type=socket.SOCK_STREAM)[0]
    sock = socket.socket(info[0], info[1], info[2])
    try:
        sock.setblocking(False)
        if info[0] in (socket.AF_INET, socket.AF_INET6):
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 2 << 20)
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 2 << 20)
        code = sock.connect_ex(info[4])
        if code not in (0, errno.EINPROGRESS, errno.EWOULDBLOCK, errno.EAGAIN):
            raise OSError(code, os.strerror(code))
    except OSError:
        sock.close()
        raise
    return sock


def fetch_flags(acklevel=0, hdronly=False):
    """An x2.FetchFlags with ACKLEVEL and HDRONLY."""
    flags = x2_gen.FetchFlags()
    flags.acklevel = acklevel
    flags.hdronly = 1 if hdronly else 0
    return flags


class Options:
    """What a run connects to and how.

    GW names the gateways: a comma list of host:port, or a list of them, dialed
    in turn over TCP.  TOKEN is a bearer token, None logging in with no
    credentials.  HB asks for heartbeats: the x2cli library beats once a second
    and drops a connection silent for ten; HBTIMEOUT is the gateway's idle drop
    to ask for, in seconds.  PUBCREDIT asks for pubcredit, after which a
    publish that does not fit is refused why no_room and PubRoom says when to
    publish again.  CONN_MAX_RETRY is the passes over the gateways per
    outage, the time before the first login included.  CONN_BACKOFF is the least
    time between two dials of one gateway, and CONN_TIMEOUT the time a dial has
    to answer, both in seconds, a CONN_TIMEOUT of 0 waiting forever.  ENV is
    the cluster a gateway must announce in its connect answer before the token
    goes out; a gateway that announces another ends the run Unauthorized, with
    the error's mismatch, and an empty ENV checks none.  FSID is the
    16-byte filesystem id the cluster must name, or None to take the first one
    named.  PROC_ID is the ams.ProcId of the app's request ids, which must be
    nonzero; the default is an x2write proc.  DIALER, for tests, makes each
    connection in place of dial_tcp: it takes the (host, port) and returns a
    socket that is connected or connecting, and raises OSError for a dial that
    fails at once."""

    def __init__(self, gw='', token=None, hb=True, hbtimeout=0, pubcredit=True,
                 conn_max_retry=20, conn_backoff=0.5, conn_timeout=5.0, fsid=None,
                 proc_id=None, dialer=None, env=''):
        self.gw = gw
        self.token = token
        self.env = env
        self.hb = hb
        self.hbtimeout = hbtimeout
        self.pubcredit = pubcredit
        self.conn_max_retry = conn_max_retry
        self.conn_backoff = conn_backoff
        self.conn_timeout = conn_timeout
        self.fsid = fsid
        self.proc_id = proc_id
        self.dialer = dialer

    def proc(self):
        """The value of the ams.ProcId that the app's request ids carry."""
        if self.proc_id is None:
            proc_id = ams_gen.ProcId()
            proc_id.proctype = ams_gen.Proctype_x2write
        else:
            proc_id = self.proc_id
        ret = getattr(proc_id, 'value', proc_id)
        if ret == 0:
            raise ValueError('the app needs a nonzero proc id')
        return ret

    def config(self, ngw):
        """The Config of the x2cli library for NGW gateways."""
        return Config(proc_id=self.proc(), ngw=ngw, hb=bool(self.hb), hbtimeout=self.hbtimeout,
                      pubcredit=bool(self.pubcredit), conn_max_retry=self.conn_max_retry,
                      conn_backoff=int(self.conn_backoff * 1e9),
                      conn_timeout=int((self.conn_timeout or 0) * 1e9),
                      fsid=bytes(self.fsid) if self.fsid else b'',
                      token=self.token.encode() if self.token else b'', env=self.env or '')


def frame(msg):
    """MSG as the bytes of one frame: a generated message object encoded, and
    bytes as they are."""
    if isinstance(msg, (bytes, bytearray, memoryview)):
        ret = bytes(msg)
    else:
        buf = bytearray(msg.size())
        msg.encode_into(buf)
        ret = bytes(buf)
    return ret


def _payload(records):
    """RECORDS, whole frames in a list or back to back in one bytes, as one
    bytes."""
    return bytes(records) if isinstance(records, (bytes, bytearray, memoryview)) \
        else b''.join(records)


class Client:
    """The app's handle on the x2cli library during a run.  Its calls are valid
    only on the loop's thread, inside a handler or an input function, and each
    returns at once.  A request returns None when the x2cli library took it,
    and a Refusal, the generated x2.Refusal (why, seq), when it refused it.  A
    refused request sends only the records of a publish ahead of the refusal's
    seq.  The answers come later as events.

    The app picks the request id of every request that carries one, with
    rid().  A stream is named by the stream id an Opened gave."""

    def __init__(self, loop, proc):
        self._loop = loop
        self._proc = proc
        self._next = 1

    def rid(self):
        """A request id that this run has not given out, an int.  The events
        that answer a request carry it."""
        self._loop.check()
        ret = self._next
        self._next += 1
        return ret

    def open(self, rid, name, mode='read', replica='A'):
        """Open every stream NAME selects, in MODE (a name of MODES, or an x2
        Openmode value) under REPLICA, as request RID.  Each stream answers with
        Opened, and OpenEnd ends the open.  The x2cli library opens each stream
        again after a lost connection, so open each stream once."""
        mode = MODES[mode] if isinstance(mode, str) else mode
        replica = ord(replica) if isinstance(replica, str) else replica
        name = name.encode() if isinstance(name, str) else bytes(name)
        return self._loop.call(self._loop.cli.open, self.request_id(rid), mode, replica, name)

    def close_open(self, rid):
        """End open RID and release its hold on each of its streams.  A stream
        that no other open holds then closes, and Closed answers it."""
        return self._loop.call(self._loop.cli.close_open, self.request_id(rid))

    def fetch(self, rid, sid, beg, end=ev.TAIL, flags=None):
        """Read positions [BEG, END) of SID, a stream, partition or lane id an
        Opened gave, as request RID; an END of TAIL follows the live tail.
        FLAGS is an x2.FetchFlags (fetch_flags builds one).  The records
        arrive as Records events, each position once, and FetchEnd ends the
        fetch.  The x2cli library carries the fetch across a lost
        connection."""
        flags = x2_gen.FetchFlags() if flags is None else flags
        return self._loop.call(self._loop.cli.fetch, self.request_id(rid), x2_gen.StreamId(sid),
                               beg, end, flags)

    def abort(self, rid, text=b''):
        """End fetch RID; FetchEnd follows.  It also ends a watch that the app
        sent with send, whose end then comes as a GwMsg."""
        text = text.encode() if isinstance(text, str) else bytes(text)
        return self._loop.call(self._loop.cli.fetch_abort, self.request_id(rid), text)

    def publish(self, sid, seq, records):
        """Publish RECORDS on writer SID, whole frames in a list or back to back
        in one bytes: the first at seqno SEQ and record i at SEQ+i.  A refusal
        for pubcredit (why no_room) names in its seq the first record that did
        not go out, and PubRoom says when to publish from there."""
        return self._loop.call(self._loop.cli.publish, x2_gen.StreamId(sid), seq,
                               _payload(records))

    def publish_ack(self, rid, sid, records):
        """Publish RECORDS on writer SID with an ack, as request RID: the
        gateway numbers them and answers Acked with their positions, or
        Rejected.  The answer dies with a lost connection."""
        return self._loop.call(self._loop.cli.publish_ack, self.request_id(rid),
                               x2_gen.StreamId(sid), _payload(records))

    def sync(self, sid):
        """Ask where writer SID's stream ends once every record sent before is
        sequenced.  One SyncEnd ends it, across a lost connection too."""
        return self._loop.call(self._loop.cli.sync, x2_gen.StreamId(sid))

    def close_stream(self, sid):
        """Close stream SID; Closed answers once its publishes are
        sequenced."""
        return self._loop.call(self._loop.cli.close_stream, x2_gen.StreamId(sid))

    def send(self, msg):
        """Send one x2 message, a frame or a generated message object, as it is:
        a query, a command, a watch, the watch rate, in-order delivery.  The
        answers come back as GwMsg and GwError.  State again on every AuthOk
        what belongs to the session.  A message that carries a request id takes
        it from request_id."""
        return self._loop.call(self._loop.cli.send, frame(msg))

    def appmsg_register(self, text):
        """Register TEXT, the canonical text of an openacr layout of one of the
        app's messages, str or bytes, which must already be on /sys/schema.  It
        returns at once, and Appmsg comes when the layout gets its cluster type
        number or a refusal.  From then on the client sends each message of the
        layout under the cluster's number, and hands the app each record under
        the app's own.  A publish of such a message is refused why 9
        (x2_gen.Refusal_why_unsettled) until the layout has its number."""
        text = text.encode() if isinstance(text, str) else bytes(text)
        return self._loop.call(self._loop.cli.appmsg_register, text)

    def metric_def(self, name, typ, unit, label=b''):
        """Define the metric NAME, <client>.<name>, of TYP (an x2_gen.MetricType_ value)
        in UNIT (x2_gen.Unit_), which the app publishes through its session at the gateway,
        and return its Metric; a name defined already returns its metric.  The gateway
        keeps it as client.<principal>.<client>.<name>, and the client restates the table
        on every login.  LABEL is the label tuple, empty to keep the metric off /metrics.
        A refusal comes back as GwError under metric.request_id (x2.metric_id_q tells it)
        and ends nothing."""
        name = name.encode() if isinstance(name, str) else name
        label = label.encode() if isinstance(label, str) else label
        return self._loop.metric_call(self._loop.cli.metric_def, name, typ, unit, label)

    def metric_set(self, metric, value):
        """Set METRIC to VALUE, counting one update, when it differs from the value it
        holds.  Values set before the loop next writes go out once."""
        self._loop.metric_call(self._loop.cli.metric_set, metric, value)

    def metric_set_n(self, metric, value, n):
        """Set METRIC to VALUE with N updates in all."""
        self._loop.metric_call(self._loop.cli.metric_set_n, metric, value, n)

    def metric_undef(self, metric):
        """Retire METRIC."""
        self._loop.metric_call(self._loop.cli.metric_undef, metric)

    def metric_settle_ask(self):
        """Ask to hear that the gateway handled every metric message sent so far, refusals
        included; metric_settled turns true once it did.  A process that ends after its
        last metric waits for it."""
        self._loop.metric_call(self._loop.cli.metric_settle_ask)

    def metric_settled(self):
        """True when the settle the app asked for is done."""
        self._loop.check()
        return self._loop.cli.metric_settled()

    def appmsg_cluster_type(self, msg):
        """The cluster's type number of the outermost app message in MSG, the
        bytes of a message: its own type when that is a number of the cluster's
        range, the number the cluster gave it when the app registered its
        layout, or 0 when it is neither."""
        self._loop.check()
        return self._loop.cli.appmsg_cluster_type(msg)

    def request_id(self, rid):
        """The x2.RequestId of the app's request id RID: the id that the
        Client's requests carry, and the one that a request the app formats
        itself and sends with send carries."""
        return x2_gen.RequestId(proc_id=ams_gen.ProcId(self._proc), value=rid)

    def pause(self, paused):
        """Hold the gateway's input while PAUSED, and release it after.  The
        x2cli library stops counting silence meanwhile."""
        ret = self._loop.call(self._loop.cli.read_pause, bool(paused))
        self._loop.pause_changed(bool(paused))
        return ret

    def leave(self):
        """End the x2cli library on purpose.  Disconnected, if a connection was
        up, and Ended follow, and the run then returns."""
        return self._loop.call(self._loop.cli.leave)


class _Link:
    """One connection: its socket, the gateway address ADDR it was dialed to,
    whether the dial finished (UP), the bytes read and not yet framed (RX), the
    bytes to write (TX), and the interest the loop watches its socket with."""

    __slots__ = ('sock', 'addr', 'up', 'rx', 'tx', 'read', 'write')

    def __init__(self, sock, addr):
        self.sock = sock
        self.addr = addr
        self.up = False
        self.rx = bytearray()
        self.tx = bytearray()
        self.read = False
        self.write = False


class Loop:
    """What the threaded loop and the asyncio loop share: the x2cli library,
    the Client, the connection's bytes, and the delivery of events and items.
    A subclass waits for the inputs and calls the methods named on_* for each;
    it implements _watch, wake and _done."""

    def __init__(self, opts, handler, inputs):
        self.opts = opts
        self.handler = handler
        self.inputs = list(inputs)
        self.targets = endpoint(opts.gw)
        self.cli = X2cli(opts.config(len(self.targets)))
        self.client = Client(self, opts.proc())
        self.dialer = opts.dialer or dial_tcp
        self.thread = None
        self.link = None
        # the next gateway of the rotation to dial
        self.turn = 0
        # the last failed dial or lost connection, (addr, error, dial): the
        # socket's exception, None for a connection the gateway closed or the
        # loop hung up, and whether it failed as a dial
        self.failure = None
        # how the gateways failed before the first login, from Unreachable
        self.unreachable = None
        # the events that the x2cli library made and the handler has not seen
        self.pending = collections.deque()
        # reports the loop owes the x2cli library, made before the next input
        self.later = collections.deque()
        self.acting = False
        # the app made a metric call that the next end of an input or a handler carries out
        self.metric_dirty = False
        self.paused = False
        self.done = False
        self.error = None
        self.last_tick = 0.0

    # ------------------------------------------------------------------
    # the x2cli library's calls and outputs

    def check(self):
        """Raise unless the caller is on the loop's thread, inside a handler or
        an input function."""
        if not self.acting or threading.get_ident() != self.thread:
            raise RuntimeError('a Client call is valid on the loop\'s thread, inside a handler '
                               'or an input function')

    def call(self, fn, *args):
        """Make the Client's request FN with ARGS, carry out what the x2cli
        library output, and return its refusal or None.  The events it made
        reach the handler once the current handler or input function
        returns."""
        self.check()
        ret = fn(*args)
        self._apply()
        return ret

    def _apply(self):
        """Carry out the x2cli library's outputs in order: a gateway frame goes
        to the connection, DIAL and HANGUP act on it, and an event joins the
        ones the handler has not seen."""
        for out in self.cli.take():
            if isinstance(out, (bytes, bytearray)):
                if self.link is not None and self.link.up:
                    self.link.tx += out
            elif out is DIAL:
                self._dial()
            elif out is HANGUP:
                self._hangup()
            else:
                self.pending.append(self._event(out))

    def _event(self, msg):
        """The event of the UA message MSG, with the transport facts it
        carries."""
        addr = None
        error = None
        typ = msg.TYPE
        if typ == x2_gen.UAAuthOkMsg.TYPE and self.link is not None:
            addr = self.link.addr
        elif typ == x2_gen.UADisconnectedMsg.TYPE and self.failure is not None:
            addr, error = self.failure[0], err_text(self.failure[1])
        elif typ == x2_gen.UAUnreachableMsg.TYPE and self.failure is not None:
            error = str(self.failure[1]) if self.failure[1] is not None else None
        e = ev.event(msg, addr, error)
        if typ == x2_gen.UAUnreachableMsg.TYPE:
            why = {x2_gen.UAUnreachableMsg_why_dial: 'the dial failed',
                   x2_gen.UAUnreachableMsg_why_timeout: 'the dial timed out',
                   x2_gen.UAUnreachableMsg_why_lost: 'the connection was lost before the login'}
            self.unreachable = e.error or why.get(e.why, 'no gateway answered')
        return e

    def act(self, fn, *args):
        """Handle one input: run FN with ARGS, which calls the x2cli library or
        the app, and then hand the handler every event that made, in order.
        An exception the app raises ends the run with it."""
        if self.done:
            return
        outer = self.acting
        self.acting = True
        try:
            fn(*args)
            while self.pending and not self.done:
                e = self.pending.popleft()
                self.handler(self.client, e)
                if isinstance(e, ev.Ended):
                    self._ended(e)
            # the metrics the app set during the input and its handlers go out once, as one
            # frame per value, not one per set
            self._flush_metrics()
        except BaseException as err:
            self._fail(err)
        finally:
            self.acting = outer

    def metric_call(self, fn, *args):
        """Make the Client's metric request FN with ARGS.  Its outputs are carried out
        once the current input or handler returns, so the values the app sets meanwhile
        go out once."""
        self.check()
        ret = fn(*args)
        self.metric_dirty = True
        return ret

    def _flush_metrics(self):
        """Carry out the outputs that the app's metric calls owe, once, at the end of
        the input or the handler that made them."""
        if self.metric_dirty:
            self.metric_dirty = False
            self._apply()

    def _report(self, fn, *args):
        """Make the loop's report FN with ARGS to the x2cli library, and carry
        out its outputs."""
        fn(*args)
        self._apply()

    def _ended(self, e):
        """The handler saw the x2cli library's end E: the run is over."""
        failure = None
        if self.failure is not None:
            failure = (self.failure[0], err_text(self.failure[1]), self.failure[2])
        self.error = self.error or end_error(e.reason, self.unreachable, failure, self.cli.mismatch())
        self.done = True

    def _fail(self, err):
        """The app raised ERR: leave the x2cli library, drop what it says of
        it, and end the run with ERR."""
        self.error = self.error or err
        if not self.done:
            self.cli.leave()
            for out in self.cli.take():
                if out is HANGUP:
                    self._hangup()
            self.pending.clear()
        self.done = True

    def result(self):
        """Raise what ended the run, or return None when the app left."""
        if self.error is not None:
            raise self.error

    # ------------------------------------------------------------------
    # the loop's inputs

    def begin(self):
        """Start the run: the inputs, the clock and the x2cli library."""
        self.thread = threading.get_ident()
        for inp in self.inputs:
            inp._attach(self)
        self.last_tick = time.monotonic()
        self.act(self._report, self.cli.tick, time.time_ns())
        self.act(self._report, self.cli.start)

    def finish(self):
        """End the run: close the connection and let go of the inputs."""
        link, self.link = self.link, None
        if link is not None:
            self._close(link)
        for inp in self.inputs:
            inp._detach()

    def service(self):
        """Make what the loop owes after any input: the reports it put off, a
        tick when the clock moved, the items of the inputs, and the writes."""
        while self.later and not self.done:
            self.later.popleft()()
        now = time.monotonic()
        if now - self.last_tick >= 0.001 and not self.done:
            self.last_tick = now
            self.act(self._report, self.cli.tick, time.time_ns())
        self._take_items()
        if self.link is not None and not self.done:
            self._flush(self.link)
        if self.done:
            self._done()

    def busy(self):
        """True when the loop has work that waits for no input: a report it
        put off, or an item it may take now."""
        return bool(self.later) or self._items_ready()

    def _room(self):
        """True when the loop may take an item: the connection's unsent bytes
        are below SENDBUF."""
        return self.link is None or len(self.link.tx) < SENDBUF

    def _items_ready(self):
        return self._room() and any(inp._ready() for inp in self.inputs)

    def _take_items(self):
        """Hand the app up to _ITEMS_PER_PASS items, taking one from each input
        in turn, while the connection has room."""
        n = 0
        more = True
        while more and n < _ITEMS_PER_PASS and not self.done:
            more = False
            for inp in self.inputs:
                if self.done or not self._room():
                    break
                item = inp._take()
                if item is not None:
                    self.act(inp._deliver, self.client, item)
                    n += 1
                    more = True

    def on_tick(self):
        """The timer fired."""
        self.service()

    def on_writable(self, link):
        """LINK's socket can take bytes: a dial finished, or a write may go
        on."""
        if link is not self.link or self.done:
            return
        if not link.up:
            code = link.sock.getsockopt(socket.SOL_SOCKET, socket.SO_ERROR)
            if code:
                self.act(self._dial_failed, link, OSError(code, os.strerror(code)))
            else:
                link.up = True
                self._watch(link, not self.paused, bool(link.tx))
                self.act(self._report, self.cli.dialed, True)
        else:
            self._flush(link)

    def on_readable(self, link):
        """LINK's socket holds bytes or its end: frame what arrived, and hand
        the x2cli library each frame in turn."""
        if link is not self.link or not link.up or self.paused or self.done:
            return
        try:
            data = link.sock.recv(_CHUNK)
        except (BlockingIOError, InterruptedError):
            return
        except OSError as e:
            self.act(self._lost, link, e)
            return
        if not data:
            self.act(self._lost, link, None)
            return
        link.rx += data
        self._frames(link)

    def _frames(self, link):
        """Hand the x2cli library each whole frame of LINK's bytes, one input
        at a time, while the input is not paused.  A length below a header's or
        above the largest frame, or a type of the UA range, which only the
        x2cli library makes, is a bad frame, which ends the connection."""
        rx = link.rx
        pos = 0
        n = len(rx)
        bad = False
        # copy each frame once, out of a view of the bytes, and release the view
        # before dropping the framed bytes: a bytearray with a live view refuses
        # to shrink
        with memoryview(rx) as view:
            while pos + _HDR_LEN <= n and not self.paused and self.link is link and not self.done:
                typ, length = _HDR.unpack_from(view, pos)
                if length < _HDR_LEN or length > _MAXFRAME or 3200 <= typ < 3300:
                    bad = True
                    break
                if pos + length > n:
                    break
                frame = bytes(view[pos:pos + length])
                pos += length
                self.act(self._report, self.cli.frame, frame)
        if bad:
            self.act(self._bad_frame, link)
        else:
            del rx[:pos]

    # ------------------------------------------------------------------
    # the connection

    def _dial(self):
        """DIAL: connect to the next gateway of the rotation.  A dial that fails
        at once is reported once the current call is done."""
        addr = self.targets[self.turn % len(self.targets)]
        self.turn += 1
        try:
            sock = self.dialer(addr)
        except OSError as e:
            self.failure = (addr, e, True)
            self.later.append(lambda: self.act(self._report, self.cli.dialed, False))
            return
        self.link = _Link(sock, addr)
        self._watch(self.link, False, True)

    def _dial_failed(self, link, err):
        """LINK's dial failed with ERR."""
        self.link = None
        self._close(link)
        self.failure = (link.addr, err, True)
        self._report(self.cli.dialed, False)

    def _hangup(self):
        """HANGUP: end the connection, or the dial that is out, which then
        failed for its deadline."""
        link, self.link = self.link, None
        if link is not None:
            self._close(link)
            if link.up:
                self.failure = (link.addr, None, False)
            else:
                self.failure = (link.addr, socket.timeout('timed out'), True)

    def _lost(self, link, err):
        """LINK ended with the socket error ERR, None when the gateway closed
        it."""
        self.link = None
        self._close(link)
        self.failure = (link.addr, err, False)
        self._report(self.cli.lost)

    def _bad_frame(self, link):
        """LINK's bytes do not frame."""
        self.link = None
        self._close(link)
        self.failure = (link.addr, None, False)
        self._report(self.cli.bad_frame)

    def _flush(self, link):
        """Write what LINK holds, as far as the socket takes it, and watch for
        room for the rest."""
        if not link.up:
            return
        tx = link.tx
        failed = None
        while tx:
            try:
                n = link.sock.send(tx)
            except (BlockingIOError, InterruptedError):
                break
            except OSError as e:
                failed = e
                break
            del tx[:n]
        if failed is not None:
            self.act(self._lost, link, failed)
        elif self.link is link:
            self._watch(link, not self.paused, bool(tx))

    def _close(self, link):
        """Close LINK's socket, and stop watching it."""
        self._watch(link, False, False)
        try:
            link.sock.close()
        except OSError:
            pass

    def pause_changed(self, paused):
        """The app held or released the gateway's input.  A release frames the
        bytes that waited."""
        self.paused = paused
        link = self.link
        if link is not None and link.up:
            self._watch(link, not paused, bool(link.tx))
            if not paused and link.rx:
                self.later.append(lambda: self._frames(link))
                self.wake()

    # ------------------------------------------------------------------
    # what a subclass implements

    def _watch(self, link, read, write):
        """Watch LINK's socket for READ and for WRITE; both False ends the
        watch."""
        raise NotImplementedError

    def wake(self):
        """Make the loop look at the inputs soon, from any thread."""
        raise NotImplementedError

    def _done(self):
        """The run is over: stop waiting."""


class _SelectLoop(Loop):
    """The loop on the calling thread, which waits on a selector."""

    def __init__(self, opts, handler, inputs):
        super().__init__(opts, handler, inputs)
        self.sel = selectors.DefaultSelector()
        self.wake_r, self.wake_w = socket.socketpair()
        self.wake_r.setblocking(False)
        self.wake_w.setblocking(False)
        self.woken = False
        self.wake_lock = threading.Lock()

    def _watch(self, link, read, write):
        mask = (selectors.EVENT_READ if read else 0) | (selectors.EVENT_WRITE if write else 0)
        old = (selectors.EVENT_READ if link.read else 0) | (selectors.EVENT_WRITE if link.write else 0)
        if mask == old:
            return
        if old == 0:
            self.sel.register(link.sock, mask, link)
        elif mask == 0:
            self.sel.unregister(link.sock)
        else:
            self.sel.modify(link.sock, mask, link)
        link.read = read
        link.write = write

    def wake(self):
        with self.wake_lock:
            if self.woken:
                return
            self.woken = True
        try:
            self.wake_w.send(b'\0')
        except (BlockingIOError, OSError):
            pass

    def _unwake(self):
        """Take the wake bytes, and then let the next wake send one.  The loop
        takes the items after this, so an item fed before a wake that found
        the flag still set is taken in the same pass."""
        try:
            while self.wake_r.recv(4096):
                pass
        except (BlockingIOError, OSError):
            pass
        with self.wake_lock:
            self.woken = False

    def run(self):
        self.sel.register(self.wake_r, selectors.EVENT_READ, None)
        try:
            self.begin()
            self.service()
            while not self.done:
                timeout = 0 if self.busy() else max(0.0, self.last_tick + TICK - time.monotonic())
                for key, mask in self.sel.select(timeout):
                    if self.done:
                        break
                    if key.data is None:
                        self._unwake()
                        continue
                    if mask & selectors.EVENT_WRITE:
                        self.on_writable(key.data)
                    if mask & selectors.EVENT_READ:
                        self.on_readable(key.data)
                self.service()
        finally:
            self.finish()
            self.sel.close()
            self.wake_r.close()
            self.wake_w.close()
        return self.result()


def run(opts, handler, inputs=()):
    """Run the x2cli library with OPTS (Options) on the calling thread until it
    ends.  HANDLER(client, event) takes each event in order, and each input of
    INPUTS (lines, queue) hands its items to its own function.  It returns when
    the app left (Client.leave), and raises the end reason otherwise
    (x2.error), or what a handler or an input function raised."""
    return _SelectLoop(opts, handler, inputs).run()
