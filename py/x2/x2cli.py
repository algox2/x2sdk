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
# Source: py/x2/x2cli.py
#

"""The x2cli library: the client's protocol logic as a state machine with no
socket, clock or thread.

The x2cli contract (txt/x2/x2cli.md, revision 10) defines it.  The app's
requests are calls (start, open, close_open, fetch, fetch_abort, publish,
publish_ack, sync, close_stream, send, read_pause, leave, and the metric calls
metric_def, metric_set, metric_set_n, metric_undef, metric_settle_ask), and so are the
loop's reports (dialed, lost, bad_frame, tick) and each gateway frame the loop
reads (frame).  A request that the x2cli library refuses returns a Refusal,
and nothing of it goes out, except the records of a publish ahead of the
refusal's seq.  Every call may add outputs, which the loop takes in order with
take() after the call: a gateway frame as bytes, the order DIAL or HANGUP, or
an event for the app as a generated UA message (x2_gen.UAOpenedMsg and the
rest).

The behavior is lib_x2cli's, as the contract states it, and the conformance
comptests (atf_x2cli.%) check it against lib_x2cli on a cluster.  The producer,
which is the app, numbers its records and owns their seqnos.  After a lost
connection it takes the eof that UAOpenedMsg reports and replays from its own
source.  The gateway drops every record below its line, so a replay from any
earlier position is safe.  The x2cli library keeps no copy of a record and
never sends one twice.

The app picks every request id.  The x2cli library's own requests, the reopens
after a lost connection and the closes, carry Config.proc_id and count from
2^40, as lib_x2cli's NextLibRequestId does.  An answer to a reopen reaches the
app under the id of the app's open.

The x2cli library holds four kinds of state, each a class below: an open the
app made (_Open), a stream an open answered (_Stream), a fetch the app made
(_Fetch), and the pubcredit grant of a partition on the current connection
(_Grant).  Each action of the wire model is one method, named after the
lib_x2cli call the contract names for it, and each calls _act with the
action's name as it begins, so a trace names each action.

This module imports only the generated codecs, and nothing of the loop that
runs it.
"""

import struct

import algo_lib
import lib_x2prot
from gen import algo_gen, ams_gen, lib_x2prot_gen, x2_gen, x2db_gen

_HDR = struct.Struct('<II')

# The revision of the x2cli contract (txt/x2/x2cli.md) this x2cli library
# keeps.
CONTRACT = 10

# The first request id value of the x2cli library's own requests.  The app keeps its ids
# below it.
LIB_REQ_BASE = 1 << 40

# The first request id value of a metric definition, 2 * 2^40: the definition of the metric
# with index N goes out under this plus N, in the range [METRIC_ID_BASE, METRIC_ID_END) that
# the x2cli library's own ids never reach.
METRIC_ID_BASE = 2 << 40
METRIC_ID_END = 3 << 40
# The request id value of the metric settle request, far above any metric's index.
_METRIC_SETTLE = METRIC_ID_BASE + (1 << 39)


def metric_id_q(rid):
    """True when the request id value RID names a metric definition, live or
    retired.  A gateway that refuses a definition answers UAGwErrorMsg under such an
    id, which ends neither the client nor its checkpoint, and which the app tells from
    its own errors by this."""
    return rid is not None and METRIC_ID_BASE <= rid < METRIC_ID_END


class Metric:
    """One metric of the app (lib_x2cli's FMetric), as X2cli.metric_def returns it.  Its
    fields belong to the x2cli library; the app passes the object back to metric_set,
    metric_set_n and metric_undef.  REQUEST_ID is the value of the request id its
    definition goes out under, and a refusal of it comes back under."""

    __slots__ = ('name', 'typ', 'unit', 'label', 'index', 'request_id', 'value', 'n',
                 'def_sent', 'queued', 'gone')

    def __init__(self, name, typ, unit, label, index):
        self.name = name
        self.typ = typ
        self.unit = unit
        self.label = label
        self.index = index
        self.request_id = METRIC_ID_BASE + index
        self.value = 0
        self.n = 0
        self.def_sent = False
        self.queued = False
        self.gone = False


# A position that a record does not occupy on an axis, and the end of a fetch
# that reads the live tail.
SEQ_NONE = (1 << 64) - 1

_SEC = 1000000000
# Heartbeat interval, silence limit, and the gap between two ticks past which
# the silence count restarts, in ns.
_HB_EVERY = _SEC
_SILENCE = 10 * _SEC
_TICK_GAP = 2 * _SEC

# The roles the x2cli library holds on a stream: a read open grants the read role,
# and a lane, append or held open the write role.
_READ = 'read'
_WRITE = 'write'

# The phases of an x2cli library.
_NEW = 'new'                # made, not started
_WAITING = 'waiting'        # the next dial waits for its gateway's backoff
_DIALING = 'dialing'        # a DIAL order is out
_CONNECTING = 'connecting'  # UGConnectMsg sent
_AUTHING = 'authing'        # UGAuthMsg sent
_READY = 'ready'            # logged in
_ENDED = 'ended'            # over for good

_UP = (_CONNECTING, _AUTHING, _READY)

# The value of the null stream id, whose every axis is absent.  Zero cannot
# serve, since zero is a real position on every axis.
_NONE_SID = x2_gen.StreamId().value
# the value of the default request id, under which the gateway refuses a sync
_DEFAULT_RID = x2_gen.RequestId().value


def _axis(name):
    """The bits of a stream id that the axis NAME occupies, read off the
    generated accessor so the layout stays with the schema."""
    sid = x2_gen.StreamId(0)
    setattr(sid, name, ~0)
    return sid.value


_PART = _axis('part')
_STREAM = _axis('stream')
_LANE = _axis('lane')


def _keep(value, axes):
    """Stream id value VALUE with the axes AXES as they are and every other axis
    absent."""
    return (value & axes) | (_NONE_SID & ~axes)


def _part_of(value):
    """The partition container of stream id value VALUE."""
    return _keep(value, _PART)


def _stream_of(value):
    """The stream container of stream id value VALUE: its lane axis absent."""
    return _keep(value, _PART | _STREAM)


def _lane_of(value):
    """The lane container of stream id value VALUE: its stream axis absent."""
    return _keep(value, _PART | _LANE)


def _part_present(value):
    """True when stream id value VALUE carries a partition axis."""
    return value & _PART != _NONE_SID & _PART


def log_of(value):
    """The container that sequences stream id value VALUE: its partition where
    it has one, and the stream itself otherwise, since a stream outside any
    partition is its own log."""
    return _part_of(value) if _part_present(value) else _stream_of(value)


def stream_seq(txn, sid):
    """The first position of the record TXN, an x2_gen.Txnmsg, on the stream,
    partition or lane whose stream id value is SID, or SEQ_NONE when the record
    occupies no position there (lib_x2prot's StreamSeq).  A fetch of SID
    consumes the record from this position, and the loop numbers the record's
    messages from it.

    The answer is the first of the primary, stream and lane axes, in that
    order, whose container is SID and whose position is assigned.  The primary
    axis is the record's log once the record is sequenced, and its lane before
    that.  A lane message the sequencer has not admitted yet occupies its lane
    alone, so a stream or a partition lookup on one answers SEQ_NONE."""
    rec = txn.stream_id.value
    sealed = txn.part_seq.value != SEQ_NONE
    primary = log_of(rec) if sealed else _lane_of(rec)
    primary_seq = txn.part_seq.value if sealed else txn.lane_seq.value
    ret = SEQ_NONE
    if sid == primary and primary_seq != SEQ_NONE:
        ret = primary_seq
    elif sid == _stream_of(rec) and txn.stream_seq.value != SEQ_NONE:
        ret = txn.stream_seq.value
    elif sid == _lane_of(rec) and txn.lane_seq.value != SEQ_NONE:
        ret = txn.lane_seq.value
    return ret


def _strip(value):
    """The id of the stream, partition or lane that stream id value VALUE names,
    with a write handle's lane taken off (lib_x2cli's HandleStream).  An id with
    a stream axis loses its lane axis.  An id without one names a partition or a
    lane opened by its own path, and stays as it is."""
    ret = value
    if value & _STREAM != _NONE_SID & _STREAM:
        ret = _stream_of(value)
    return ret


def _sid(value):
    """An x2.StreamId of value VALUE."""
    return x2_gen.StreamId(value)


def _frame(msg):
    """The wire form of MSG as bytes."""
    buf = bytearray(msg.size())
    msg.encode_into(buf)
    return bytes(buf)


def _split(payload):
    """The frames PAYLOAD holds back to back, or None when a length does not
    frame it."""
    out = []
    pos = 0
    n = len(payload)
    while pos < n:
        if n - pos < 8:
            return None
        _, length = _HDR.unpack_from(payload, pos)
        if length < 8 or pos + length > n:
            return None
        out.append(bytes(payload[pos:pos + length]))
        pos += length
    return out


def _split_head(payload):
    """The frames at the head of PAYLOAD that a length frames, as
    ams::MsgHeader_curs walks them, and the bytes after the last of them."""
    out = []
    pos = 0
    n = len(payload)
    while n - pos >= 8:
        _, length = _HDR.unpack_from(payload, pos)
        if length < 8 or pos + length > n:
            break
        out.append(bytes(payload[pos:pos + length]))
        pos += length
    return out, bytes(payload[pos:])


def _role(mode):
    """The role that an open of Openmode value MODE grants."""
    return _READ if mode == x2_gen.Openmode_read else _WRITE


def _rid_key(request_id):
    """The key of x2.RequestId REQUEST_ID in the x2cli library's maps."""
    return (request_id.proc_id.value, request_id.value)


def _rid_copy(request_id):
    """A copy of x2.RequestId REQUEST_ID, so a held request keeps its own."""
    return x2_gen.RequestId(proc_id=ams_gen.ProcId(request_id.proc_id.value),
                            value=request_id.value)


class Config:
    """What the x2cli library is made with (the contract's Config).  PROC_ID is
    the value of the ams.ProcId that the x2cli library's own request ids and
    every Seqmsg carry.  NGW is the number of gateways the loop dials in turn,
    0 read as 1.  HB asks for heartbeats, and HBTIMEOUT is the gateway's idle
    drop to ask for, in seconds, 0 keeping the gateway's.  PUBCREDIT asks for
    pubcredit and counts each publish against it.  CONN_MAX_RETRY is the passes
    over the gateways per outage, CONN_BACKOFF the least time between two dials
    of one gateway and CONN_TIMEOUT the time a dial has to answer, both in ns,
    0 waiting forever.  FSID is the 16-byte id of the filesystem the cluster must
    name, or empty to take the first one named.  TOKEN is the bearer token as
    bytes, empty logging in with no credentials.  ENV is the cluster a connect
    answer must name before the login goes out, empty to check none."""

    __slots__ = ('proc_id', 'ngw', 'hb', 'hbtimeout', 'pubcredit', 'conn_max_retry',
                 'conn_backoff', 'conn_timeout', 'fsid', 'token', 'env')

    def __init__(self, proc_id, ngw=1, hb=True, hbtimeout=0, pubcredit=True, conn_max_retry=20,
                 conn_backoff=0, conn_timeout=0, fsid=b'', token=b'', env=''):
        self.proc_id = proc_id
        self.ngw = ngw
        self.hb = hb
        self.hbtimeout = hbtimeout
        self.pubcredit = pubcredit
        self.conn_max_retry = conn_max_retry
        self.conn_backoff = conn_backoff
        self.conn_timeout = conn_timeout
        self.fsid = fsid
        self.token = token
        self.env = env


# The refusal a call returns, the generated x2.Refusal: WHY is one of the
# x2_gen.Refusal_why_* values, which x2_gen.Refusal_why_Print names, and SEQ the
# first record of a publish that did not go out, 0 for every other request.  The
# call that returned it names the request.
Refusal = x2_gen.Refusal


class Order:
    """An order of the x2cli library to the loop: DIAL, dial the gateway after
    the one dialed last, or HANGUP, end the connection or the dial that is
    out."""

    __slots__ = ('name',)

    def __init__(self, name):
        self.name = name

    def __repr__(self):
        return self.name


DIAL = Order('DIAL')
HANGUP = Order('HANGUP')


class _ProtocolError(Exception):
    """The gateway broke the protocol, and the x2cli library ends."""


class _Open:
    """An open the app made with Open.

    RID is the app's request id, and SEQ the order the app made the open in.
    STATE is pending (not on the current connection), out (sent, its end not
    yet in) or ended (the gateway sent its end).  CLOSING says the app ended
    the open with CloseOpen while it was out: a stream it answers gets
    no hold and no UAOpenedMsg, and its end sends no UAOpenEndMsg.  STREAMS lists
    the held streams that the open holds."""

    __slots__ = ('rid', 'seq', 'mode', 'replica', 'name', 'state', 'closing', 'streams')

    def __init__(self, rid, seq, mode, replica, name):
        self.rid = rid
        self.seq = seq
        self.mode = mode
        self.replica = replica
        self.name = name
        self.state = 'pending'
        self.closing = False
        self.streams = []


class _Stream:
    """A held stream: one that an open answered and that neither the app nor the
    gateway has closed.

    SID is the stream's id with a write handle's lane taken off, the same across
    reopens, and HANDLE the id the gateway answered with, which every publish,
    sync and close carries.  A write answer sets HANDLE, and a read answer sets
    it only while the stream has none.  HOLDERS lists every open that holds the
    stream, in the order they first answered it, and SEQ is the order of the
    stream's first answer.  READ and WRITE say the x2cli library holds the read role
    and the write role, live or to be reopened, and UP is the set of roles
    open on the current connection.  STATE is down (no role open on the
    current connection), reopening (a reopen of the x2cli library's is out) or open.
    FETCH is the fetch carried on this stream's id, or None.  SYNC_OWED and
    CLOSE_OWED say the app's sync or close is accepted and not yet answered,
    and SYNC_SENT and CLOSE_SENT that it is out on the current connection.
    An owed close holds the stream through every role the x2cli library holds until
    it is answered.  GW_OPEN says the gateway holds the stream open on the
    current connection: an answer for it arrived here and no close of it was
    answered, whatever roles the x2cli library holds.  QUIET says a gateway close or a
    refused reopen removed the stream's last hold, so the x2cli library's own close of
    it is answered quietly; sending the app's close sets it too, since that
    close answers the app's acts so far.  A stream that the answer of a
    released open made is quiet from the start, since the app never held it.
    WMODE and WREPLICA are the mode and replica of the last write open
    answered, for a write reopen that only the owed close needs.  WNEXT is the
    write role's next position: the eof of the answer that granted it, past
    every record published since."""

    __slots__ = ('sid', 'handle', 'name', 'holders', 'read', 'write', 'up', 'seq', 'state',
                 'fetch', 'sync_owed', 'sync_sent', 'close_owed', 'close_sent', 'gw_open',
                 'quiet', 'wmode', 'wreplica', 'wnext', 'reopening', 'unsettled', 'waiting')

    def __init__(self, sid, handle, name, seq):
        self.sid = sid
        self.handle = handle
        self.name = name
        self.holders = []
        self.read = False
        self.write = False
        self.up = set()
        self.seq = seq
        self.state = 'down'
        self.fetch = None
        # the x2cli library's reopens of each role out, refused or not
        self.reopening = {_WRITE: 0, _READ: 0}
        # listed in X2cli.unsettled, and in X2cli.waiting
        self.unsettled = False
        self.waiting = False
        self.sync_owed = False
        self.sync_sent = False
        self.close_owed = False
        self.close_sent = False
        self.gw_open = False
        self.quiet = False
        self.wmode = x2_gen.Openmode_append
        self.wreplica = ord('A')
        self.wnext = 0


class _Fetch:
    """A fetch the app made with Fetch: the positions [BEG, END) of the
    stream, partition or lane SID, under the app's request id RID.

    CONSUMED is the position consumed, the next one the app wants.  OUT says
    the fetch is out on the current connection, and SENT that it went out at
    least once.  ABORT_TEXT is the text of the app's FetchAbort once one is
    out, else None.  STREAM is the held stream the fetch reads, or None once the
    x2cli library let go of it; the fetch then goes on while the connection lasts."""

    __slots__ = ('rid', 'sid', 'beg', 'end', 'flags', 'consumed', 'out', 'sent',
                 'abort_text', 'stream')

    def __init__(self, rid, sid, beg, end, flags, stream):
        self.rid = rid
        self.sid = sid
        self.beg = beg
        self.end = end
        self.flags = flags
        self.consumed = beg
        self.out = False
        self.sent = False
        self.abort_text = None
        self.stream = stream


class _Grant:
    """The pubcredit grant of one partition on the current connection, with
    lib_x2cli's arithmetic.  LIMIT is the count the gateway lets the connection
    reach, which never falls, and WINDOW the first limit.  COUNT is the publish
    bytes sent to the partition.  ASKED is the limit the x2cli library last reported its
    count under, so it reports once per limit."""

    __slots__ = ('limit', 'window', 'count', 'asked')

    def __init__(self, limit):
        self.limit = limit
        self.window = limit
        self.count = 0
        self.asked = None


class _Appmsg:
    """One layout the app registered (lib_x2cli's FAppmsg): its id, the app's
    own type number of its message, and the cluster's number once the office
    gives one, or the refusal that says why it has none.  A layout with neither
    is asked for under RID, the value of a request id of the x2cli library's,
    while the ask is out."""

    def __init__(self, sid, local_type, ctype):
        self.sid = sid
        self.local_type = local_type
        self.ctype = ctype
        self.type = 0
        self.error = ''
        self.refusal = ''  # the first stderr line of the ask; the refusal when no row answers
        self.rid = None

    def settled(self):
        return self.type != 0 or self.error != ''


def _unwrap_at(buf, at):
    """The offset in BUF of the one message the X2 wrapper at offset AT carries
    -- the payload of a keyed message, of an event-time message or of a
    headers message -- or None when that message is no wrapper, or carries none
    (lib_x2cli's UnwrapMsg).  The payload is the last member of each wrapper, so
    it ends where the wrapper does.  The decode reads a view of BUF, so a walk
    of nested wrappers copies no byte and costs time linear in the record."""
    if len(buf) - at < 8:
        return None
    typ, length = _HDR.unpack_from(buf, at)
    codec = _WRAPPER.get(typ)
    if codec is None or length > len(buf) - at:
        return None
    try:
        payload = codec.decode(memoryview(buf)[:at + length], at).payload
    except (ValueError, struct.error):
        return None
    inner = at + length - len(payload)
    ok = len(payload) >= 8 and _HDR.unpack_from(buf, inner)[1] <= len(payload)
    return inner if ok else None


def _outermost_at(buf, at):
    """The offset in BUF of the outermost app message the message at offset AT
    carries: the message inside its X2 wrappers, or AT itself when it wraps
    nothing."""
    inner = _unwrap_at(buf, at)
    while inner is not None:
        at = inner
        inner = _unwrap_at(buf, at)
    return at


class X2cli:
    """The x2cli library.  It holds one connection at a time.  Each login on a
    connection is a session at that gateway.

    CONFIG is the Config it is made with.  TRACE, when given, is a list that each
    action appends (name, args) to as it begins.  A request id is an
    x2_gen.RequestId and a stream id an x2_gen.StreamId, as on the wire."""

    def __init__(self, config, trace=None):
        self.cfg = config
        self.trace = trace
        self.proc_id = config.proc_id
        self.ngw = max(config.ngw, 1)
        self.signature = lib_x2prot_gen.Client_Signature
        fsid = bytes(config.fsid or b'')
        # the fsid every connect answer must name; None until the first one
        self.fsid = fsid if fsid and fsid != bytes(16) else None
        self.token = bytes(config.token or b'')
        # the cluster a connect answer named when it was not config.env, which
        # ended the x2cli library (mismatch); None until one did
        self.announced = None
        self.phase = _NEW
        self.out = []
        self.now = 0
        self.ticked = False
        self.paused = False
        # the connection
        self.came_up = False
        self.dial_at = 0
        self.gw = -1
        self.last_dial = {}
        self.ntried = 0
        self.npass = 0
        # gateways failed before the first login, and whether UAUnreachableMsg went
        self.nunreach = 0
        self.authed = False
        self.unreach_sent = False
        self.hb_on = False
        self.silent = 0
        self.last_hb = 0
        # the silence deadline the connect answer granted, in seconds; 0 until
        # the answer comes (_silence)
        self.hbtimeout = 0
        self.connect = None
        # the x2cli library's requests
        self.next_lib = LIB_REQ_BASE
        self.next_seq = 0
        self.opens = {}       # app request id key -> _Open
        self.streams = {}     # stripped stream id value -> _Stream
        self.fetches = {}     # app request id key -> _Fetch
        self.reopens = {}     # x2cli request id value -> [_Stream, role, answered]
        # opens whose end has not arrived (out, or pending the login), by the
        # role they ask for: each could answer any stream in that role
        self.nanswer = {_WRITE: 0, _READ: 0}
        self.fetch_at = {}    # stream id value fetched -> _Fetch, one per id
        # streams whose holds, roles or answerers changed since the last
        # settle (_touch), which the next end of an open or reopen settles
        self.unsettled = []
        # streams a settle left waiting only because an open of the app whose
        # end has not arrived could answer them: the end of the last open of a
        # role settles them again (_open_ended)
        self.waiting = []
        # what the current connection owes
        # syncs out, oldest first: [stripped stream id value, stray]
        self.syncs_out = []
        # closes out, stripped stream id value -> told marks, oldest first
        self.closes_out = {}
        self.withheld = {}    # app request id key -> ends to withhold
        # fetches the x2cli library aborted, app request id key -> its own end came
        self.aborted = {}
        self.grants = {}      # partition id value -> _Grant
        self.marks = []       # streams refused for room, in order
        # the layouts the app registered, in the order it registered them, by
        # id, by the app's number, by the cluster's number, and by the value of
        # the request id of the ask out for each
        self.appmsgs = []
        self.appmsg_by = {}
        self.appmsg_local = {}
        self.appmsg_type = {}
        self.appmsg_req = {}
        # the app's metrics, by name in the order it defined them, the ones owed to the
        # session in the order they became owed, whether the main connection's session
        # holds the table (_metric_restate), and the settle request's state
        self.metrics = {}
        self.metric_top = 0
        self.metric_send = []
        self.metric_up = False
        self.metric_settle_owed = False
        self.metric_settle_out = False
        self.metric_settle_done = False
        # the app asked again while the request was in flight, so another one follows its answer
        self.metric_settle_again = False
        self._gw = {
            x2_gen.GUConnectMsg.TYPE: self._gu_connect,
            x2_gen.GUAuthMsg.TYPE: self._gu_auth,
            x2_gen.HbMsg.TYPE: self._gu_hb,
            x2_gen.GUOpenStreamResponseMsg.TYPE: self._gu_open_response,
            x2_gen.GUCloseStreamMsg.TYPE: self._gu_close,
            x2_gen.GUAckMsg.TYPE: self._gu_ack,
            x2_gen.GUSyncMsg.TYPE: self._gu_sync,
            x2_gen.GUPubcreditMsg.TYPE: self._gu_pubcredit,
            x2_gen.Txnmsg.TYPE: self._txnmsg,
            x2_gen.GapMsg.TYPE: self._gu_gap,
            x2_gen.GUErrorMsg.TYPE: self._gu_error,
            x2_gen.GUEndRequestMsg.TYPE: self._gu_end_request,
        }
        # the messages the x2cli library reads and passes on, or keeps when they
        # answer its own appmsg ask; one that does not decode is the app's
        self._pass = {
            x2_gen.GUCmdOutputMsg.TYPE: self._gu_cmd_output,
            x2_gen.GUQueryRecMsg.TYPE: self._gu_query_rec,
        }

    # ------------------------------------------------------------------
    # the calls

    def take(self):
        """The outputs of the calls since the last take, in the order the x2cli library
        library made them: a gateway frame as bytes, the order DIAL or HANGUP,
        or an event for the app as a generated UA message."""
        self._metric_flush()
        out = self.out
        self.out = []
        return out

    def start(self):
        """Start the x2cli library (BeginConnect): it orders a dial of gateway
        0.  A start on a running x2cli library is ignored."""
        return self._not_running(early=True) or self._start()

    def open(self, request_id, mode, replica, name):
        """Open every stream NAME (bytes) selects, in Openmode value MODE and
        REPLICA (an int), under the app's REQUEST_ID (OpenStream).  Each stream
        answers with UAOpenedMsg, and UAOpenEndMsg ends the open."""
        return self._not_running() or self._open(request_id, mode, replica, name)

    def close_open(self, request_id):
        """End the app's open REQUEST_ID and release its hold on each of its
        streams (CloseOpen)."""
        return self._not_running() or self._close_open(request_id)

    def fetch(self, request_id, stream_id, beg_seq, end_seq, flags):
        """Read the positions [BEG_SEQ, END_SEQ) of the held stream, partition
        or lane STREAM_ID under the app's REQUEST_ID, with x2_gen.FetchFlags
        FLAGS (Fetch)."""
        return self._not_running() or self._fetch(request_id, stream_id, beg_seq, end_seq, flags)

    def fetch_abort(self, request_id, text):
        """End the fetch REQUEST_ID, or send UGEndRequestMsg under an id that
        names no fetch (FetchAbort).  TEXT is bytes."""
        return self._not_running() or self._fetch_abort(request_id, text)

    def publish(self, stream_id, seq, payload):
        """Publish the records PAYLOAD holds back to back on the held writer
        STREAM_ID, record k at seqno SEQ + k (PublishSeqmsg per record)."""
        return self._not_running(seq=seq) or self._publish(stream_id, seq, payload)

    def publish_ack(self, request_id, stream_id, payload):
        """Publish the messages of PAYLOAD with an ack under the app's
        REQUEST_ID on the held writer STREAM_ID (PubWrite of a UGPubMsg)."""
        return self._not_running() or self._publish_ack(request_id, stream_id, payload)

    def sync(self, stream_id):
        """Ask where the held writer STREAM_ID ends once every publish sent
        before is sequenced (Sync).  UASyncEndMsg ends it."""
        return self._not_running() or self._sync(stream_id)

    def close_stream(self, stream_id):
        """Close the held stream STREAM_ID (CloseStream)."""
        return self._not_running() or self._close_stream(stream_id)

    def send(self, msg):
        """Send MSG, the bytes of one x2 frame, as it is (out_WriteReserve of a
        raw message)."""
        return self._not_running() or self._send_raw(bytes(msg))

    def appmsg_register(self, text):
        """Register TEXT, the canonical text of an openacr layout of one of the
        app's messages, as bytes (AppmsgRegister), and return at once.  The x2cli
        library asks the office for the layout's number once the connection is
        logged in, and the app hears UAAppmsgMsg when the layout gets its number
        or a refusal.  The layout must already be on /sys/schema.  Registering a
        layout again asks nothing more, unless the office refused it: a refusal
        can be transient, such as a timeout, or end once an operator stores the
        layout or grants the capability, so the app asks again by registering
        the layout again, and hears a second UAAppmsgMsg.  A layout of a type
        number outside the app's numbers, and a second layout of a type number
        the app registered already, are refused at once and for good, through
        UAAppmsgMsg.  The
        call is refused why 1 before start and after UAEndedMsg, and why 3 when
        TEXT starts with no gendb.msg row.  A publish of a registered layout's
        message is refused why 9 until the layout has its number."""
        return self._not_running() or self._appmsg_register(bytes(text))

    def appmsg_cluster_type(self, msg):
        """The cluster's type number of the outermost app message in MSG, the
        bytes of a message (AppmsgClusterType): its own type when that is a
        number of the cluster's range, the number the office gave it when the
        app registered its layout, or 0 when it is neither."""
        buf = bytes(msg)
        at = _outermost_at(buf, 0)
        typ = _HDR.unpack_from(buf, at)[0] if len(buf) - at >= 8 else 0
        row = self.appmsg_local.get(typ)
        ret = typ if typ >= x2db_gen.Appmsg_type_first else 0
        return row.type if row is not None and typ < x2db_gen.Appmsg_type_first else ret

    def read_pause(self, paused):
        """Hold the gateway's input while PAUSED, and release it after
        (ReadPause).  The x2cli library stops counting silence meanwhile."""
        return self._not_running(early=True) or self._read_pause(paused)

    def leave(self):
        """End the x2cli library on purpose (Leave)."""
        return self._not_running() or self._leave()

    def dialed(self, ok):
        """The loop's dial finished: OK says the connection is up (Connect)."""
        if self.phase != _ENDED:
            self._on_dialed(ok)

    def lost(self):
        """The loop's connection ended: the socket's end of file or error."""
        if self.phase != _ENDED:
            self._on_lost()

    def bad_frame(self):
        """The loop could not frame the connection's bytes, which the x2cli library
        library takes as a lost connection, as lib_x2cli takes a length its
        framing refuses."""
        if self.phase != _ENDED:
            self._on_lost()

    def tick(self, now):
        """The loop's clock reads NOW, in ns."""
        if self.phase != _ENDED:
            self._on_tick(now)

    def frame(self, frame):
        """Take FRAME, one frame the gateway sent (cd_conn_read_Step).  A frame
        that arrives while no connection is up is dropped.  A frame of a type
        the x2cli library does not consume reaches the app as UAGwMsg.  A frame
        the gateway sends against the protocol ends the x2cli library.  The
        loop reports a frame of a UA type as a bad frame, since no gateway
        sends one."""
        if len(frame) < 8 or self.phase not in _UP:
            return
        typ, _ = _HDR.unpack_from(frame)
        self.silent = 0
        try:
            handler = self._gw.get(typ)
            passed = self._pass.get(typ)
            if passed is not None:
                passed(bytes(frame))
            elif handler is None:
                self._tell(x2_gen.UAGwMsg(msg=bytes(frame)))
            else:
                try:
                    msg = _GW_CODEC[typ].decode(frame)
                except (ValueError, struct.error) as e:
                    raise _ProtocolError('%s' % e)
                handler(msg, frame)
        except _ProtocolError:
            self._end(x2_gen.Reason_Protocol_error)

    # ------------------------------------------------------------------
    # outputs

    def _not_running(self, early=False, seq=0):
        """The refusal of a request while the x2cli library is not running:
        after UAEndedMsg, and before start unless EARLY says the request may
        come first.  SEQ is the first record of a publish, which a refusal of
        the whole publish names."""
        ret = None
        if self.phase == _ENDED or (self.phase == _NEW and not early):
            ret = Refusal(x2_gen.Refusal_why_not_running, seq)
        return ret

    def _send(self, msg):
        """Add the gateway message MSG to the outputs, as its frame."""
        self.out.append(_frame(msg))

    def _tell(self, msg):
        """Add the UA message MSG to the outputs, an event for the app."""
        self.out.append(msg)

    def _act(self, name, **args):
        """Record that the action NAME begins, with ARGS."""
        if self.trace is not None:
            self.trace.append((name, args))

    def _lib_rid(self):
        """The next request id of the x2cli library's own (NextLibRequestId)."""
        value = self.next_lib
        self.next_lib += 1
        return x2_gen.RequestId(proc_id=ams_gen.ProcId(self.proc_id), value=value)

    def _reserved(self, request_id):
        """True when REQUEST_ID is no app id: an app id has a nonzero proc id
        and a value below the x2cli library's own ids."""
        return request_id.proc_id.value == 0 or request_id.value >= LIB_REQ_BASE

    def _taken(self, key):
        """True when the x2cli library holds an open or a fetch under request id KEY, a
        fetch it aborted whose ends from the gateway are still to come
        included: a new fetch under that id would take the old one's answer."""
        return key in self.opens or key in self.fetches or key in self.aborted

    def _end(self, reason):
        """End the x2cli library for good for REASON, an x2.Reason value: order
        a hangup of the connection or the dial that is out, tell the app the
        connection is gone when it was up, and send UAEndedMsg with REASON."""
        if self.phase in _UP or self.phase == _DIALING:
            self.out.append(HANGUP)
        if self.phase in _UP and self.came_up:
            self._tell(x2_gen.UADisconnectedMsg())
        self.phase = _ENDED
        for s in list(self.streams.values()):
            self._end_sync(s, x2_gen.UASyncEndMsg_why_x2cli_ended)
        self._tell(x2_gen.UAEndedMsg(reason=x2_gen.Reason(reason)))

    # ------------------------------------------------------------------
    # the connection

    def _start(self):
        """Start (BeginConnect): dial gateway 0.  A start on a running x2cli
        library is ignored."""
        if self.phase == _NEW:
            self._dial(0)

    def _dial(self, gw):
        """Order a dial of gateway GW of the loop's rotation (zd_conn_dial)."""
        self._act('Dial', gw=gw)
        self.gw = gw
        self.last_dial[gw] = self.now
        self.dial_at = self.now
        self.came_up = False
        self.phase = _DIALING
        self.out.append(DIAL)

    def _dial_next(self):
        """Dial the gateway after the one dialed last, as soon as its backoff
        allows, or wait for a tick that allows it."""
        gw = (self.gw + 1) % self.ngw
        last = self.last_dial.get(gw)
        if last is None or self.now >= last + self.cfg.conn_backoff:
            self._dial(gw)
        else:
            self.phase = _WAITING

    def _failed(self, why):
        """A dial failed or a connection ended, and nothing is out: spend from
        the retry budget by lib_x2cli's ReconnectOrExit, and dial on, or end the
        x2cli library when the budget is spent.  WHY says how, as UAUnreachableMsg.why
        states it.  Before the first login, once every gateway of the rotation
        has failed, the app hears UAUnreachableMsg once, ahead of the next dial
        or the x2cli library's end; the x2cli library keeps dialing."""
        if not self.authed:
            self.nunreach += 1
            if self.nunreach >= self.ngw and not self.unreach_sent:
                self.unreach_sent = True
                self._tell(x2_gen.UAUnreachableMsg(why=why))
        self.ntried += 1
        if self.ntried >= self.ngw:
            self.ntried = 0
            self.npass += 1
            if self.npass > self.cfg.conn_max_retry:
                self._end(x2_gen.Reason_Gateway_unreachable)
                return
        self._dial_next()

    def _on_dialed(self, ok):
        """Dialed: a dial finished.  A connection that is up (OK) is sent
        UGConnectMsg, and a dial that failed spends from the budget."""
        if self.phase != _DIALING:
            return
        if not ok:
            self.phase = _WAITING
            self._failed(x2_gen.UAUnreachableMsg_why_dial)
            return
        self._act('Connect', gw=self.gw)
        self.phase = _CONNECTING
        self.came_up = True
        self.silent = 0
        self.hb_on = False
        self.hbtimeout = 0
        self._send(x2_gen.UGConnectMsg(
            heartbeat=1 if self.cfg.hb else 0,
            hbtimeout=self.cfg.hbtimeout,
            signature=algo_gen.Signature(self.signature),
            protover=x2_gen.Protover(major=x2_gen.Nsversion_major, minor=x2_gen.Nsversion_minor),
            fsid=algo_gen.Uuid(self.fsid if self.fsid is not None else bytes(16)),
            pubcredit=1 if self.cfg.pubcredit else 0))

    def _gu_connect(self, msg, frame):
        """GUConnectMsg: judge the connect answer as lib_x2cli does.  An fsid
        other than the one configured or locked by the first answer (LockFsid)
        ends the x2cli library.  The gateway judged this client's protocol
        version before it answered, so the answer is the acceptance.  An answer
        outside the handshake is a protocol error.  An answer that names a
        cluster other than config.env, the cluster the operator meant, ends the
        x2cli library (Unauthorized) before any login goes out, so the token
        stays here (cluster_mismatch in lib_x2cli's In_GUConnectMsg), and
        mismatch returns the name it gave.  Otherwise the login goes out: a
        bearer token, or empty credentials."""
        if self.phase != _CONNECTING:
            raise _ProtocolError('connect answer outside the handshake')
        fsid = bytes(msg.fsid.value)
        env = getattr(self.cfg, 'env', '') or ''
        announced = bytes(msg.clustername).decode('utf-8', 'replace')
        if self.fsid is not None and fsid != self.fsid:
            self._end(x2_gen.Reason_Bad_filesystem)
            return
        if env and announced != env:
            self.announced = announced
            self._end(x2_gen.Reason_Unauthorized)
            return
        self.fsid = fsid
        self.connect = msg
        self.hbtimeout = msg.hbtimeout
        self.hb_on = bool(self.cfg.hb) and msg.heartbeat == 1
        self.last_hb = self.now
        auth = x2_gen.UGAuthMsg(status=x2_gen.AuthStatus(x2_gen.AuthStatus_success))
        token = bytes(self.cfg.token)
        if token:
            auth.mechanism = b'OAUTHBEARER'
            auth.data = b'n,,\x01auth=Bearer ' + token + b'\x01\x01'
        self.phase = _AUTHING
        self._send(auth)

    def mismatch(self):
        """The config's env and the cluster a connect answer named when it was
        not that env, which ended the x2cli library, as a pair, or None when
        no answer did."""
        return None if self.announced is None else (self.cfg.env, self.announced)

    def _gu_auth(self, msg, frame):
        """GUAuthMsg: a successful login logs the connection in (_login).  A
        login answered unavailable, a valid credential the cluster admits no
        login for now, is a lost connection, which dials again within the retry
        budget.  Any other refused login ends the x2cli library.  An answer
        outside the handshake is a protocol error."""
        if self.phase != _AUTHING:
            raise _ProtocolError('login answer outside the handshake')
        if msg.status.value == x2_gen.AuthStatus_unavailable:
            self.out.append(HANGUP)
            self._lose()
            return
        if msg.status.value != x2_gen.AuthStatus_success:
            self._end(x2_gen.Reason_Unauthorized)
            return
        self._login(bytes(msg.username))

    def _login(self, user):
        """The connection logged in (h_auth_ok).  The app hears UAAuthOkMsg, both
        retry counts clear, and the x2cli library restates its opens to the new session:
        every open the gateway has not ended goes out under the app's id in the
        order the app made it (OpenSendDrain).  Then each held stream's roles
        are recomputed from the opens that hold it: a role that no open holds
        the stream through lapses here, and each other role is opened again
        under an id of the x2cli library's, the write role first, unless an open of that
        role being sent again could answer it (SendReopen)."""
        self._act('Login')
        self.phase = _READY
        self.authed = True
        self.ntried = 0
        self.npass = 0
        c = self.connect
        self._tell(x2_gen.UAAuthOkMsg(acklevel=c.acklevel, hbtimeout=c.hbtimeout, user=user,
                                        clustername=bytes(c.clustername)))
        for op in sorted(self.opens.values(), key=lambda o: o.seq):
            if op.state == 'pending':
                self._open_send(op)
        resent = {_role(op.mode) for op in self.opens.values() if op.state == 'out'}
        for s in sorted(self.streams.values(), key=lambda s: s.seq):
            if s.write and not self._holds(s, _WRITE):
                self._drop_write(s)
            s.read = self._holds(s, _READ)
            for role in (_WRITE, _READ):
                if self._holds(s, role) and role not in resent:
                    self._send_reopen(s, role)
                elif self._holds(s, role):
                    # the resent open's end settles the role
                    self._wait(s)
            self._maybe_close(s)
        # the layouts the app registered are asked for now, again when an ask
        # went with a lost connection
        self._appmsg_login()
        self._metric_restate()

    def _silence(self):
        """The gateway silence, in ns, after which the x2cli library hangs the
        connection up: the deadline the connect answer granted (hbtimeout), or
        10 s before the answer or when it granted 0."""
        return self.hbtimeout * _SEC if self.hbtimeout else _SILENCE

    def _gu_hb(self, msg, frame):
        """HbMsg from the gateway: input, which frame already counted."""

    def _on_lost(self):
        """Lost or BadFrame: the connection is gone (_lose).  A bad frame is a
        loss, as lib_x2cli takes a length its framing refuses."""
        if self.phase in _UP:
            self._lose()

    def _lose(self):
        """Model action Lose: the connection is gone and the x2cli library sees
        it.

        The app hears UADisconnectedMsg.  Every answer the gateway owed on the
        connection goes with it: opens that were out go out again at the next
        login, and held streams go down and open again then, with the roles
        that their holders need at the login, which recomputes them.  A reopen
        the gateway refused and whose end never came is settled as its end
        would settle it (_lose_role).  A stream that nothing holds is dropped.
        Syncs and closes that were out are owed again.  Fetches that were out wait for
        their stream to open again, except a fetch whose range is delivered,
        whose abort was out, or whose stream the x2cli library let go of, which ends
        now.  Grants, stall marks and withheld ends go.  Then the retry budget
        is spent from and the next gateway dialed."""
        self._act('Lose')
        self.phase = _WAITING
        self._tell(x2_gen.UADisconnectedMsg())
        self.metric_up = False
        for key, op in list(self.opens.items()):
            if op.state == 'out':
                if op.closing:
                    self._open_drop(op)
                else:
                    op.state = 'pending'
        refused = [r for r in self.reopens.values() if r[3]]
        self.reopens.clear()
        for s in self.streams.values():
            s.reopening = {_WRITE: 0, _READ: 0}
        for r in sorted(refused, key=lambda r: r[1] != _WRITE):
            if self.streams.get(r[0].sid) is r[0]:
                self._lose_role(r[0], r[1], r[4], r[5])
        for s in list(self.streams.values()):
            s.state = 'down'
            s.up = set()
            s.sync_sent = False
            s.close_sent = False
            s.gw_open = False
            # roles stay until the login settles them; only a stream with no
            # role, no holder and nothing that could answer it is let go of
            if not (s.write or s.read):
                self._maybe_close(s)
        for key, f in list(self.fetches.items()):
            if not f.out:
                continue
            f.out = False
            if f.abort_text is not None:
                self._fetch_end(f, 1, f.abort_text)
            elif f.stream is None:
                self._fetch_end(f, 1, b'')
            elif f.end != SEQ_NONE and f.consumed >= f.end:
                self._fetch_end(f, 0, b'')
        self.syncs_out.clear()
        self.closes_out.clear()
        self.withheld.clear()
        self.aborted.clear()
        self.grants.clear()
        self.marks = []
        self.hb_on = False
        self._failed(x2_gen.UAUnreachableMsg_why_lost)

    def _on_tick(self, now):
        """Tick: the clock moved to NOW.  With heartbeats granted, a connection
        silent for the deadline the gateway granted (_silence, 10 s by default)
        of watched time is hung up and lost, and HbMsg goes out
        once a second.  A tick more than 2 s after the last one, and every tick
        while the app holds the input, restarts the silence count.  A dial
        that has not answered within conn_timeout fails, and a dial that waits
        for its backoff goes out once the backoff allows.  The first tick
        starts the clock: every time taken before it counts from it, so a dial
        deadline runs from the first tick after the dial."""
        prev = self.now
        self.now = now
        gap = not self.ticked or self.now - prev > _TICK_GAP
        if not self.ticked:
            self.dial_at = self.now
            self.last_hb = self.now
            self.last_dial = {gw: self.now for gw in self.last_dial}
        self.ticked = True
        if self.phase in _UP:
            if gap or self.paused:
                self.silent = 0
            else:
                self.silent += self.now - prev
            if self.hb_on and self.silent >= self._silence():
                self.out.append(HANGUP)
                self._lose()
            elif self.hb_on and self.now - self.last_hb >= _HB_EVERY:
                self.last_hb = self.now
                self._send(x2_gen.HbMsg())
        elif self.phase == _DIALING:
            if self.cfg.conn_timeout and self.now - self.dial_at >= self.cfg.conn_timeout:
                self.out.append(HANGUP)
                self.phase = _WAITING
                self._failed(x2_gen.UAUnreachableMsg_why_timeout)
        elif self.phase == _WAITING:
            self._dial_next()

    def _read_pause(self, paused):
        """ReadPause: the app holds or releases the gateway's input.  The loop
        acts on it; the x2cli library stops counting silence."""
        self.paused = bool(paused)

    def _leave(self):
        """Leave: end the x2cli library on purpose."""
        self._end(x2_gen.Reason_Success)

    # ------------------------------------------------------------------
    # opening and closing streams

    def _open(self, rid, mode, replica, name):
        """Open (OpenStream): open every stream NAME selects, in MODE and
        REPLICA, under the app's id RID.  It goes out now when the connection is
        logged in, and at the next login otherwise."""
        key = _rid_key(rid)
        if self._reserved(rid):
            return Refusal(x2_gen.Refusal_why_reserved)
        if self._taken(key):
            return Refusal(x2_gen.Refusal_why_in_use)
        op = _Open(_rid_copy(rid), self.next_seq, mode, replica, bytes(name))
        self.next_seq += 1
        self.opens[key] = op
        self.nanswer[_role(op.mode)] += 1
        if self.phase == _READY:
            self._open_send(op)

    def _open_send(self, op):
        """Send open OP under the app's id (OpenSendDrain).  Its held streams
        wait for its answers."""
        self._act('OpenSend', rid=op.rid.value)
        op.state = 'out'
        self._send(x2_gen.UGOpenStreamMsg(request_id=op.rid, mode=x2_gen.Openmode(op.mode),
                                          replica=op.replica, name=op.name))

    def _send_reopen(self, s, role):
        """Open ROLE of held stream S again under an id of the x2cli library's, by its
        resolved name, in the mode and replica of its first holder of that role
        (SendReopen).  A read reopen opens it read.  The x2cli library reopens only a
        role that a holder holds S through, so a reopen never goes out in
        another role's mode.  A role that only the owed close holds is
        reopened in the mode and replica of the last write open answered."""
        self._act('Reopen', sid=s.sid, role=role)
        op = next((o for o in s.holders if _role(o.mode) == role), None)
        if role == _READ:
            mode = x2_gen.Openmode_read
        else:
            mode = op.mode if op is not None else s.wmode
        replica = op.replica if op is not None else s.wreplica
        rid = self._lib_rid()
        if s.state == 'down':
            s.state = 'reopening'
        # the stream, the role, whether an answer came, whether it was refused,
        # and whether an error came under its id, a refusal or a timeout
        # [stream, role, answered, refused, refusal reason, refusal text, heard]
        self.reopens[rid.value] = [s, role, False, False, x2_gen.Reason(), b'', False]
        s.reopening[role] += 1
        self._send(x2_gen.UGOpenStreamMsg(request_id=rid, mode=x2_gen.Openmode(mode),
                                          replica=replica, name=s.name))

    def _gu_open_response(self, msg, frame):
        """GUOpenStreamResponseMsg: an open answered one stream, and granted the
        role of its mode.

        A reopen of the x2cli library's own brings that role of its stream up again, and
        the UAOpenedMsg carries the id of the stream's first open that still
        holds it through the role.  When only the owed close holds the role,
        the answer opens it and tells the app nothing.  When no holder holds it
        any more, the answer grants nothing and sends no UAOpenedMsg; the role
        lapses at the reopen's end.  An answer to a released open opens its
        role when the role has not lapsed, and grants nothing when it has.  Any
        answer for a stream means the gateway holds it open on this
        connection.
        An open of the app's becomes a holder of the stream, and the UAOpenedMsg
        carries its id.  A stream that comes up sends its owed fetch, sync and
        close ahead of the UAOpenedMsg.  An answer that no open holds, from an
        open the app ended or a reopen of a stream the x2cli library let go of, leaves a
        stream that no open holds, which the x2cli library closes (_maybe_close).  That
        close is quiet when the answer of a released open made the stream.  An
        answer to no open is a protocol error."""
        sid = _strip(msg.stream_id.value)
        key = _rid_key(msg.request_id)
        op = None
        reopen = None
        if msg.request_id.proc_id.value == self.proc_id and msg.request_id.value in self.reopens:
            reopen = self.reopens[msg.request_id.value]
            reopen[2] = True
            role = reopen[1]
            if self.streams.get(reopen[0].sid) is not reopen[0]:
                reopen = None
        elif key in self.opens and self.opens[key].state == 'out':
            op = self.opens[key]
            role = _role(op.mode)
        else:
            raise _ProtocolError('open answer for no open')
        self._act('Opened', sid=sid, role=role, eof=msg.end_seq)
        held = self.streams.get(sid)
        if held is None and op is not None and op.closing:
            # a released open answers a stream the x2cli library does not hold: the
            # answer grants nothing, and the x2cli library keeps the stream only to know
            # the gateway holds it open.  The app never held the stream, so the
            # close the x2cli library sends of it is quiet
            held = _Stream(sid, msg.stream_id.value, bytes(msg.name), self.next_seq)
            self.next_seq += 1
            held.quiet = True
            self.streams[sid] = held
            self._touch(held)
        if held is not None:
            held.gw_open = True
            self._touch(held)
        lapsed = held is not None and not (held.write if role == _WRITE else held.read)
        if (reopen is not None and not self._holds(reopen[0], role)) or (
                op is not None and op.closing and lapsed):
            # nothing holds the role any more, or a released open answers a
            # role that lapsed: the answer grants nothing, though what waits
            # for the stream to open on the connection goes out
            if held is not None:
                self._restate(held)
            self._maybe_close(held)
            return
        # an answer for a write role already open on the connection may come
        # from an eof query that misses records sent since, so only the answer
        # that grants the role sets the next position
        granted = role == _WRITE and not (held is not None and _WRITE in held.up)
        s = self._grant(sid, msg.stream_id.value, bytes(msg.name), role)
        if op is not None and role == _WRITE:
            s.wmode = op.mode
            s.wreplica = op.replica
        if granted:
            s.wnext = msg.end_seq
        rid = None
        # an open that held the stream before is answered again after a lost
        # connection: the app hears a reopen, as it does a reopen's answer
        again = reopen is not None
        if op is not None and not op.closing:
            again = op in s.holders
            if not again:
                s.holders.append(op)
                op.streams.append(s)
            rid = op.rid
        elif reopen is not None:
            # the first open that holds the role, or none when only the owed
            # close holds it, which tells the app nothing
            first = next((o for o in s.holders if _role(o.mode) == role), None)
            rid = first.rid if first is not None else None
        self._restate(s)
        if rid is None:
            self._maybe_close(s)
            return
        self._tell(x2_gen.UAOpenedMsg(request_id=_rid_copy(rid), stream_id=_sid(sid),
                                        eof=msg.end_seq, beg_seq=msg.beg_seq,
                                        part_beg_seq=msg.part_beg_seq, single=msg.single,
                                        reopen=again, write=role == _WRITE, name=bytes(msg.name)))

    def _grant(self, sid, handle, name, role):
        """Record that the gateway granted ROLE on stream SID to this session,
        under id HANDLE and resolved NAME, and return the held stream, made
        when the x2cli library held none.  A write answer takes HANDLE as the write
        handle and opens the read role too, since the gateway grants the
        session the read role with every open, so a read holder it serves
        needs no read reopen."""
        s = self.streams.get(sid)
        if s is None:
            s = _Stream(sid, handle, name, self.next_seq)
            self.next_seq += 1
            self.streams[sid] = s
            self._touch(s)
        if role == _WRITE:
            s.write = True
            s.handle = handle
            s.up.add(_READ)
        s.read = True
        s.name = name
        s.up.add(role)
        s.state = 'open'
        s.gw_open = True
        return s

    def _restate(self, s):
        """Send what stream S owes now that a role of it is open on this
        connection, or that a reopen of it ended (StreamFollow): its fetch from
        the position consumed (StreamReread), with the first answer whichever
        role it is for once no reopen of the read role is out (that reopen's
        end sends it, or ends it with retcode 1 when refused), then its owed
        sync once the write role is up, then its
        owed close (StreamResend).  Nothing goes out for a stream the gateway
        does not hold open on this connection: a refused write reopen can end
        before the read reopen is answered, and a fetch sent then would name a
        stream the session has not opened.  The close takes the write role the sync
        needs, so it waits while the sync waits (_sync_waits).  The login
        reopens the read role and the write role under two ids, and the gateway
        may answer either first.  When the read answer comes first, the write
        role is not open yet, so the sync waits for the write answer.  A close
        sent now would reach the gateway ahead of the sync.  The gateway would
        refuse the sync or answer it after the close, and the app would hear
        neither.  The wait ends at the write answer, which sends the sync and
        then the close, or at the end of a refused write reopen, which drops
        the sync (_gu_end_request).  Each goes out once per connection."""
        f = s.fetch
        if f is not None and not f.out and s.gw_open and s.reopening[_READ] == 0:
            self._send_fetch(f)
        if s.sync_owed and not s.sync_sent and _WRITE in s.up:
            self._send_sync(s)
        if s.close_owed and not s.close_sent and self._closable(s) and not self._sync_waits(s):
            self._send_close(s)

    def _closable(self, s):
        """True when a close of stream S may go out on this connection: the
        gateway holds the stream open on it, whatever roles are up."""
        return self.phase == _READY and s.gw_open

    def _sync_waits(self, s):
        """True while the app's sync of stream S waits to go out (SyncWaitQ):
        the app owes it, it is out on no connection, and the x2cli library still
        holds the write role it waits for.  The app made the sync before any close
        it owes on S, since _sync refuses a sync while a close is owed, so that
        close goes out behind it (_restate, _close_stream)."""
        return s.sync_owed and not s.sync_sent and s.write

    def _close_stream(self, stream_id):
        """CloseStream: close the held stream STREAM_ID for every open that
        holds it.  The close goes out now when the stream is open on the
        connection, and when it opens again otherwise.  It also waits behind
        the app's sync of the stream while that sync waits to go out
        (_sync_waits), so the gateway reads the two in the order the app made
        them; the write answer or the end of a refused write reopen sends it
        (_restate).  It is owed until the gateway answers it userreq, and the
        one UAClosedMsg of that answer answers every holder."""
        s = self._app_stream(_strip(stream_id.value))
        if s is None:
            return Refusal(x2_gen.Refusal_why_unknown)
        if s.close_owed:
            return Refusal(x2_gen.Refusal_why_in_use)
        s.close_owed = True
        s.quiet = False
        self._touch(s)
        if self._closable(s) and not self._sync_waits(s):
            self._send_close(s)

    def _send_close(self, s, told=True):
        """Send the close of held stream S under its write handle.  TOLD says
        its userreq answer reaches the app; a quiet one is only counted."""
        self._act('CloseStream', sid=s.sid)
        s.close_sent = True
        self.closes_out.setdefault(s.sid, []).append(told)
        # the app's close answers its acts on the stream so far, so a close the
        # x2cli library sends after it, of the stream a late answer opened again, is quiet
        if s.close_owed:
            s.quiet = True
        self._send(x2_gen.UGCloseStreamMsg(request_id=self._lib_rid(), stream_id=_sid(s.handle)))

    def _close_open(self, rid):
        """CloseOpen: end the app's open RID and release its hold on each of
        its streams.  A stream that another open still holds stays held
        with the roles it has.  A stream that no open holds is closed once no
        open that could select it is unanswered (_maybe_close).  An open the
        gateway has not ended is kept, closing, until its end."""
        key = _rid_key(rid)
        if self._reserved(rid):
            return Refusal(x2_gen.Refusal_why_reserved)
        op = self.opens.get(key)
        if op is None or op.closing:
            return Refusal(x2_gen.Refusal_why_unknown)
        self._act('CloseOpen', rid=rid.value)
        released = list(op.streams)
        for s in released:
            s.holders.remove(op)
            s.quiet = False
            self._touch(s)
        op.streams = []
        # the release is the app's act on the holds of every stream no open
        # holds: the open could answer it, or held it until a gateway close
        # took the hold
        for s in self.streams.values():
            if not s.holders:
                s.quiet = False
        if op.state == 'out':
            op.closing = True
        else:
            self._open_drop(op)
        for s in released:
            self._maybe_close(s)

    def _maybe_close(self, s):
        """Settle held stream S once nothing holds it: no open holds it, no close
        is owed, and no open or reopen out could answer it.  The x2cli library closes it
        when the gateway holds it open on the connection, one close at a time,
        whatever roles it holds, and drops it without a close otherwise.  The
        close's answer reaches the app as UAClosedMsg when the app removed the
        last hold.  It is quiet when a gateway close or a refused reopen removed
        it, or when the app never held the stream.  The x2cli library lets go of the
        stream either way."""
        if s is None or self._held(s) or self.streams.get(s.sid) is not s:
            return
        if self._could_answer(s, _WRITE) or self._could_answer(s, _READ):
            if self._waits_on_open(s, _WRITE) or self._waits_on_open(s, _READ):
                self._wait(s)
            return
        if s.gw_open and self.phase == _READY and not self.closes_out.get(s.sid):
            self._send_close(s, told=not s.quiet)
        self._forget(s)

    def _touch(self, s):
        """List held stream S for the next settle (_settle_touched): its holds,
        its roles or what could answer it changed."""
        if not s.unsettled:
            s.unsettled = True
            self.unsettled.append(s)

    def _wait(self, s):
        """List held stream S as waiting for the end of the app's opens."""
        if not s.waiting:
            s.waiting = True
            self.waiting.append(s)

    def _waits_on_open(self, s, role):
        """Whether only an open of the app whose end has not arrived could
        answer ROLE of stream S."""
        return self.nanswer[role] > 0 and s.reopening[role] == 0

    def _open_ended(self, op):
        """Open OP ended or went: it answers nothing more.  The end of the last
        open of its role lists every stream that waited for the opens for the
        next settle."""
        role = _role(op.mode)
        self.nanswer[role] -= 1
        if self.nanswer[role] == 0:
            waiting, self.waiting = self.waiting, []
            for s in waiting:
                s.waiting = False
                self._touch(s)

    def _settle_touched(self, roles_first):
        """Settle every held stream listed since the last settle (_touch), in
        the order the streams were first answered, as a settle of every stream
        would: no other stream's holds, roles or answerers changed, so a settle
        of it would do nothing, and opens ending one after another would
        otherwise cost the square of the streams held.  An open's end closes
        the streams nothing holds first, then works the roles out again
        (_settle_roles); a reopen's end does it the other way round
        (ROLES_FIRST)."""
        todo, self.unsettled = self.unsettled, []
        for s in todo:
            s.unsettled = False
        todo.sort(key=lambda s: s.seq)
        steps = (self._settle_held, self._settle_unheld)
        if not roles_first:
            steps = steps[::-1]
        for step in steps:
            for s in todo:
                if self.streams.get(s.sid) is s:
                    step(s)

    def _settle_held(self, s):
        """Work the roles of held stream S out again, on a logged-in
        connection (_settle_roles)."""
        if self.phase == _READY:
            self._settle_roles(s)

    def _settle_unheld(self, s):
        """Close or drop held stream S when no open holds it (_maybe_close)."""
        if not self._held(s):
            self._maybe_close(s)

    def _forget(self, s):
        """Let go of held stream S for every open that holds it: it is not
        opened again, and a publish or sync on it is refused.  Its fetch goes
        on while the connection lasts when it is out, and ends now otherwise.
        The app's open requests stay: the app owns each id until its
        CloseOpen."""
        self._act('Forget', sid=s.sid)
        self._stray_sync(s)
        self._end_sync(s, x2_gen.UASyncEndMsg_why_role_ended)
        if self.streams.get(s.sid) is s:
            del self.streams[s.sid]
        if s in self.marks:
            self.marks.remove(s)
        f = s.fetch
        s.fetch = None
        if f is not None:
            f.stream = None
            if not f.out:
                self._fetch_end(f, 1, b'')
        holders = s.holders
        s.holders = []
        for op in holders:
            if s in op.streams:
                op.streams.remove(s)

    def _gu_close(self, msg, frame):
        """GUCloseStreamMsg: a stream closed, named by its real id.

        Reason userreq answers the oldest close the x2cli library has out on the stream,
        reaches the app as UAClosedMsg unless that close was quiet, and ends the x2cli
        library's hold on the stream for every holder; one with no close out is a
        protocol error.  Any other reason is the gateway's own close of a held stream.
        Preempted ends both roles: the app hears UAClosedMsg when the x2cli library
        holds a role of the stream, and the x2cli library lets go of it, which completes
        an owed close; one of a stream whose roles are gone tells nothing, and only
        clears the x2cli library's fact that the gateway holds the stream open, so no
        close of it goes out.  Revoked, deleted and partclose end the write role alone
        (_end_write).  A gateway close of a stream the x2cli library does not hold is
        dropped.  An app close that was out still gets its userreq answer, which is
        counted and told."""
        sid = _strip(msg.stream_id.value)
        reason = msg.reason.value
        s = self.streams.get(sid)
        if reason == x2_gen.Closereason_userreq:
            marks = self.closes_out.get(sid)
            if not marks:
                raise _ProtocolError('close answer with no close out')
            told = marks.pop(0)
            if s is not None:
                self._end_all(s)
            if told:
                self._tell(x2_gen.UAClosedMsg(stream_id=_sid(sid),
                                                reason=x2_gen.Closereason(reason)))
        elif s is not None and reason == x2_gen.Closereason_preempted:
            # the gateway closed the stream, so it holds it open no more
            s.gw_open = False
            if s.write or s.read:
                if s.write:
                    self._tell_write_end(s, x2_gen.UAWriteEndMsg_why_closed, closereason=reason)
                s.quiet = True
                self._end_all(s, close=x2_gen.UAClosedMsg(stream_id=_sid(sid),
                                                             reason=x2_gen.Closereason(reason)))
        elif s is not None and s.write:
            self._end_write(s, reason)

    def _end_all(self, s, close=None):
        """A close of stream S that the gateway handled ended every hold and
        both roles, and the gateway holds the stream open no more.  An app
        close that was out is answered.  The app hears CLOSE, when given, once
        the owed sync has ended.  The x2cli library keeps the stream while something
        out could answer it, unknown to the app (_maybe_close)."""
        self._drop_write(s)
        if close is not None:
            self._tell(close)
        s.read = False
        s.up = set()
        s.state = 'down'
        s.gw_open = False
        self._touch(s)
        if s.close_sent:
            s.close_owed = False
            s.close_sent = False
        for op in s.holders:
            if s in op.streams:
                op.streams.remove(s)
        s.holders = []
        self._complete_close(s)
        self._maybe_close(s)

    def _end_write(self, s, reason):
        """The gateway ended the session's write role on held stream S with
        REASON.  Each open that holds S for writing hears UAWriteEndMsg and
        releases its hold, and the x2cli library no longer holds the write role, so
        its owed sync ends and its stall mark goes.  The read holders keep the
        stream.  A stream left with no holder is let go of."""
        self._act('EndWrite', sid=s.sid, reason=reason)
        writers = [op for op in s.holders if _role(op.mode) == _WRITE]
        self._tell_write_end(s, x2_gen.UAWriteEndMsg_why_closed, closereason=reason)
        self._drop_write(s)
        for op in writers:
            s.holders.remove(op)
            op.streams.remove(s)
        self._touch(s)
        self._complete_close(s)
        # the gateway acted last on the holds, so the x2cli library's own close is
        # quiet until the app releases or closes again
        s.quiet = True
        self._maybe_close(s)

    def _drop_write(self, s, reason=None, text=b''):
        """The x2cli library no longer holds the write role on held stream S, so the
        sync it owed ends, UASyncEndMsg why role_ended with the REASON and TEXT of a
        refused reopen, and its stall mark can never raise a UAPubRoomMsg.  A
        sync that was out stays counted as a stray."""
        self._stray_sync(s)
        s.write = False
        s.up.discard(_WRITE)
        self._touch(s)
        self._end_sync(s, x2_gen.UASyncEndMsg_why_role_ended, reason, text)
        if s in self.marks:
            self.marks.remove(s)

    def _end_sync(self, s, why, reason=None, text=b'', eof=0):
        """End the owed sync of stream S, when it has one: the app hears
        UASyncEndMsg for WHY, with EOF when answered and the gateway's REASON and
        TEXT when it gave one."""
        if s.sync_owed:
            s.sync_owed = False
            s.sync_sent = False
            self._tell(x2_gen.UASyncEndMsg(stream_id=_sid(s.sid), eof=eof, why=why,
                                             reason=reason if reason is not None else x2_gen.Reason(),
                                             text=bytes(text)))

    def _tell_write_end(self, s, why, closereason=0, reason=None, text=b''):
        """Tell each open that holds stream S through the write role that the
        role ended: UAWriteEndMsg for WHY, with the gateway's CLOSEREASON or REASON
        and TEXT, in the order the opens answered."""
        for op in s.holders:
            if _role(op.mode) == _WRITE:
                self._tell(x2_gen.UAWriteEndMsg(
                    request_id=_rid_copy(op.rid), stream_id=_sid(s.sid), why=why,
                    closereason=x2_gen.Closereason(closereason),
                    reason=reason if reason is not None else x2_gen.Reason(), text=bytes(text)))

    def _stray_sync(self, s):
        """Mark the sync of stream S that is out, when one is, a stray: its
        answer or refusal is spent on it and credited to nothing."""
        if s.sync_sent:
            for e in self.syncs_out:
                if e[0] == s.sid and not e[1]:
                    e[1] = True
                    break
            s.sync_sent = False

    def _complete_close(self, s):
        """An owed close of stream S that holds nothing more is complete: the
        gateway closed or refused every role it held.  A close that is out
        still gets its userreq answer, counted and told."""
        if s.close_owed and not (s.write or s.read):
            s.close_owed = False
            self._touch(s)

    # ------------------------------------------------------------------
    # publishing and pubcredit

    def _writer(self, stream_id):
        """The held stream that a publish names by STREAM_ID, and the reason to
        refuse the publish, 0 when the stream is open for writing on a
        logged-in connection."""
        s = self._app_stream(_strip(stream_id.value))
        why = 0
        if s is None:
            why = x2_gen.Refusal_why_unknown
        elif not s.write:
            why = x2_gen.Refusal_why_read_only
        elif s.close_owed or self.closes_out.get(s.sid) or _WRITE not in s.up \
                or self.phase != _READY:
            # a close out takes every role when the gateway handles it
            why = x2_gen.Refusal_why_not_open
        return s, why

    def _publish(self, stream_id, seq, payload):
        """Publish (PublishSeqmsg per record): send each record of PAYLOAD as one
        Seqmsg, record k at seqno SEQ + k, under the stream's current write
        handle.  Pubcredit stops the publish at the first record it has no room
        for, which the refusal names; the records ahead of it went out.  A
        payload that does not split into whole frames is refused as unknown,
        after the check that the stream is held."""
        recs = _split(payload)
        if recs is None and self._app_stream(_strip(stream_id.value)) is not None:
            return Refusal(x2_gen.Refusal_why_unknown, seq)
        s, why = self._writer(stream_id)
        if why:
            return Refusal(why, seq)
        if seq > s.wnext:
            # past the next position: a gap behind a reopen the producer has
            # not replayed from
            return Refusal(x2_gen.Refusal_why_past_next, seq)
        if not self._appmsg_out_ok(recs):
            return Refusal(x2_gen.Refusal_why_unsettled, seq)
        # the app's messages leave with the cluster's type numbers
        recs = [self._appmsg_out(r) for r in recs]
        for i, rec in enumerate(recs):
            at = seq + i
            frame = _frame(x2_gen.Seqmsg(stream_id=_sid(s.handle), seq=algo_gen.SeqType(at),
                                         src=ams_gen.ProcId(self.proc_id),
                                         timestamp=algo_gen.UnTime(self.now), payload=rec))
            if not self._pub_write(s, len(frame)):
                return Refusal(x2_gen.Refusal_why_no_room, at)
            self._act('Publish', sid=s.sid, seq=at)
            self.out.append(frame)
            s.wnext = max(s.wnext, at + 1)
        return None

    def _publish_ack(self, rid, stream_id, payload):
        """PublishAck (PubWrite of a UGPubMsg): send the messages of PAYLOAD in
        one UGPubMsg under the app's id RID and the stream's current write
        handle, counted against pubcredit as a whole.  The gateway numbers them
        and answers with one GUAckMsg."""
        if self._reserved(rid):
            return Refusal(x2_gen.Refusal_why_reserved)
        s, why = self._writer(stream_id)
        if why:
            return Refusal(why)
        # the frames that parse are checked and translated, as lib_x2cli walks
        # them, and the bytes after them go out as written
        recs, rest = _split_head(payload)
        if not self._appmsg_out_ok(recs):
            return Refusal(x2_gen.Refusal_why_unsettled)
        if recs:
            # the app's messages leave with the cluster's type numbers
            payload = b''.join(self._appmsg_out(r) for r in recs) + rest
        frame = _frame(x2_gen.UGPubMsg(request_id=_rid_copy(rid), stream_id=_sid(s.handle),
                                       timestamp=algo_gen.UnTime(self.now),
                                       record=bytes(payload)))
        if not self._pub_write(s, len(frame)):
            return Refusal(x2_gen.Refusal_why_no_room)
        self._act('PublishAck', sid=s.sid, rid=rid.value)
        self.out.append(frame)
        return None

    def _pub_write(self, s, n):
        """Count a publish of N wire bytes on stream S against the grant of its
        partition, with lib_x2cli's arithmetic, and say whether it may go out.

        It fits when the connection holds no grant on the partition, when the
        count plus N stays within the limit, or when N is larger than the
        window (PubRoomQ).  One that fits adds N to the count, and when the
        count plus N then passes the limit the gateway hears the count ahead of
        the publish (PubWrite).  One that does not fit tells the gateway the
        count (PubStall) and marks the stream for UAPubRoomMsg.  Each report goes
        once per limit."""
        if not self.cfg.pubcredit:
            return True
        part = _part_of(s.handle)
        g = self.grants.get(part)
        if g is None:
            return True
        fits = g.count + n <= g.limit or n > g.window
        if fits:
            g.count += n
            if g.count + n > g.limit:
                self._ask_credit(part, g)
        else:
            self._ask_credit(part, g)
            if s not in self.marks:
                self.marks.append(s)
        return fits

    def _ask_credit(self, part, g):
        """Report grant G's count on partition PART with UGPubcreditMsg, once
        per limit."""
        if g.asked != g.limit:
            g.asked = g.limit
            self._send(x2_gen.UGPubcreditMsg(stream_id=_sid(part), nbyte=g.count))

    def _gu_pubcredit(self, msg, frame):
        """GUPubcreditMsg (In_GUPubcreditMsg): the first on a partition makes
        its grant, and a later one raises its limit, which never falls.  A
        raise sends UAPubRoomMsg for each stream of the partition refused for
        room, in the order they were refused, and clears their marks."""
        part = _part_of(msg.stream_id.value)
        g = self.grants.get(part)
        if g is None:
            self.grants[part] = _Grant(msg.maxbyte)
            return
        if msg.maxbyte <= g.limit:
            return
        g.limit = msg.maxbyte
        woken = [s for s in self.marks if _part_of(s.handle) == part]
        for s in woken:
            self.marks.remove(s)
            self._tell(x2_gen.UAPubRoomMsg(stream_id=_sid(s.sid)))

    def _gu_ack(self, msg, frame):
        """GUAckMsg.  Under the default request id it refuses a Seqmsg, and
        reaches the app as UARejectedMsg with the refused seqno, which the write
        role's next position falls back to.  Under the app's
        id it answers a PublishAck: Success as UAAckedMsg with the positions
        the messages took, any other reason as UARejectedMsg with beg 0."""
        rid = _rid_copy(msg.request_id)
        sid = _sid(_strip(msg.stream_id.value))
        reason = msg.reason.value
        if msg.request_id.proc_id.value == 0 and msg.request_id.value <= 1:
            if reason != x2_gen.Reason_Success:
                s = self.streams.get(sid.value)
                if s is not None:
                    s.wnext = min(s.wnext, msg.beg_seq)
                self._tell(x2_gen.UARejectedMsg(request_id=rid, stream_id=sid, beg=msg.beg_seq,
                                                  reason=x2_gen.Reason(reason)))
        elif reason == x2_gen.Reason_Success:
            # a publish with an ack leaves the write role's next position
            # alone: the gateway's counter of sequenced publishes, which the
            # position follows, moves only on an accepted Seqmsg
            self._tell(x2_gen.UAAckedMsg(request_id=rid, stream_id=sid, beg=msg.beg_seq,
                                           end=msg.end_seq))
        else:
            self._tell(x2_gen.UARejectedMsg(request_id=rid, stream_id=sid, beg=0,
                                              reason=x2_gen.Reason(reason)))

    # ------------------------------------------------------------------
    # syncing

    def _sync(self, stream_id):
        """Sync: ask where the held writer STREAM_ID ends once every publish
        sent before the sync is sequenced.  The sync goes out now when the
        stream's write role is open on the connection, and when it opens again
        otherwise.  One sync per stream is owed at a time.  The x2cli library
        refuses the sync as read only when it holds no write role on the
        stream."""
        s = self._app_stream(_strip(stream_id.value))
        why = 0
        if s is not None and s.sync_owed:
            why = x2_gen.Refusal_why_in_use
        elif s is None:
            why = x2_gen.Refusal_why_unknown
        elif not s.write:
            why = x2_gen.Refusal_why_read_only
        elif s.close_owed or self.closes_out.get(s.sid):
            why = x2_gen.Refusal_why_not_open
        if why:
            return Refusal(why)
        s.sync_owed = True
        if _WRITE in s.up and self.phase == _READY:
            self._send_sync(s)
        return None

    def _send_sync(self, s):
        """Send the sync of held stream S under its write handle."""
        self._act('Sync', sid=s.sid)
        s.sync_sent = True
        self.syncs_out.append([s.sid, False])
        self._send(x2_gen.UGSyncMsg(stream_id=_sid(s.handle)))

    def _gu_sync(self, msg, frame):
        """GUSyncMsg: a sync answered, naming its stream.  The gateway answers
        the syncs of one stream in the order it got them, so the answer is
        spent on the oldest sync out on its stream, a stray first when it went
        out earlier.  A stray's answer is dropped; otherwise the app hears
        UASyncEndMsg why answered with the eof.  An answer with no sync out on
        the stream is a protocol error."""
        sid = _strip(msg.stream_id.value)
        e = next((e for e in self.syncs_out if e[0] == sid), None)
        if e is None:
            raise _ProtocolError('sync answer with no sync out')
        self.syncs_out.remove(e)
        s = self.streams.get(sid)
        if not e[1] and s is not None and s.sync_sent:
            self._act('Synced', sid=sid, eof=msg.eof)
            self._end_sync(s, x2_gen.UASyncEndMsg_why_answered, eof=msg.eof)

    def _sync_refused(self, msg):
        """A GUErrorMsg under the default id refuses a sync, and answers the
        sync it is spent on: the oldest stray, which tells nobody, or else the
        oldest sync out, which ends with UASyncEndMsg why refused: it is no longer owed
        and is not sent again, so the app may sync again."""
        e = next((e for e in self.syncs_out if e[1]), None) or self.syncs_out[0]
        self.syncs_out.remove(e)
        s = self.streams.get(e[0])
        if not e[1] and s is not None and s.sync_sent:
            self._end_sync(s, x2_gen.UASyncEndMsg_why_refused, msg.reason, msg.text)

    def _fetch(self, rid, stream_id, beg_seq, end_seq, flags):
        """Fetch: read the positions [BEG_SEQ, END_SEQ) of the held stream,
        partition or lane STREAM_ID under the app's id RID, with FLAGS.  The
        fetch goes out now when the stream is open on the connection, and when
        it opens again otherwise.  One fetch is carried per stream id."""
        key = _rid_key(rid)
        sid = _strip(stream_id.value)
        if self._reserved(rid):
            return Refusal(x2_gen.Refusal_why_reserved)
        if self._taken(key) or sid in self.fetch_at:
            return Refusal(x2_gen.Refusal_why_in_use)
        s = self._app_stream(sid)
        if s is None:
            return Refusal(x2_gen.Refusal_why_unknown)
        f = _Fetch(_rid_copy(rid), sid, beg_seq, end_seq, x2_gen.FetchFlags(flags.value), s)
        self.fetches[key] = f
        self.fetch_at[sid] = f
        s.fetch = f
        if s.gw_open and self.phase == _READY:
            self._send_fetch(f)
        return None

    def _send_fetch(self, f):
        """Send fetch F from its position consumed to the end of its range."""
        self._act('Fetch', sid=f.sid, beg=f.consumed)
        f.out = True
        f.sent = True
        self._send(x2_gen.UGFetchMsg(request_id=f.rid, stream_id=_sid(f.sid),
                                     beg_seq=f.consumed, end_seq=f.end, flags=f.flags))

    def _fetch_end(self, f, retcode, text):
        """Fetch F ended: the app hears UAFetchEndMsg with RETCODE and TEXT, and
        the x2cli library lets go of the fetch."""
        self._act('FetchEnd', sid=f.sid, retcode=retcode)
        self._drop_fetch(f)
        self._tell(x2_gen.UAFetchEndMsg(request_id=f.rid, retcode=retcode, text=text))

    def _drop_fetch(self, f):
        """Let go of fetch F without a word."""
        key = _rid_key(f.rid)
        if self.fetches.get(key) is f:
            del self.fetches[key]
        if self.fetch_at.get(f.sid) is f:
            del self.fetch_at[f.sid]
        if f.stream is not None and f.stream.fetch is f:
            f.stream.fetch = None
        f.stream = None

    def _fetch_abort(self, rid, text):
        """FetchAbort: end the carried fetch RID.  A fetch that is out is ended
        with UGEndRequestMsg, and the gateway's end completes it.  A fetch that
        is not out ends at once with retcode 1.  An id the x2cli library
        carries no fetch under goes out as it is, which ends a watch or a
        subscription the app sent with Send.  An id that names an open, or a
        fetch whose abort is already out, is refused as in use."""
        key = _rid_key(rid)
        text = bytes(text)
        if self._reserved(rid):
            return Refusal(x2_gen.Refusal_why_reserved)
        f = self.fetches.get(key)
        if key in self.opens or (f is not None and f.abort_text is not None):
            return Refusal(x2_gen.Refusal_why_in_use)
        if f is not None and not f.out:
            self._fetch_end(f, 1, text)
            return None
        if f is None and self.phase != _READY:
            return Refusal(x2_gen.Refusal_why_not_open)
        if f is not None:
            f.abort_text = text
        self._act('FetchAbort', rid=rid.value)
        self._send(x2_gen.UGEndRequestMsg(request_id=_rid_copy(rid), text=text))
        return None

    def _txnmsg(self, msg, frame):
        """Txnmsg (In_Txnmsg): a record, named on three axes.  Every carried
        fetch out whose position consumed the record covers on the fetch's
        stream id (stream_seq) takes it: the app hears one UARecordsMsg with the
        whole Txnmsg under that fetch's id, whose SKIP counts the record's
        leading messages below the position consumed, which the fetch delivered
        already.  The fetch's position then moves past the record's messages.
        A fetch whose position consumed reached its end takes no more.  A
        record no fetch takes is dropped."""
        for f in list(self.fetches.values()):
            if not f.out or f.consumed >= f.end:
                continue
            pos = stream_seq(msg, f.sid)
            if pos != SEQ_NONE and pos <= f.consumed < pos + msg.nmsg:
                self._act('Records', sid=f.sid, pos=pos, nmsg=msg.nmsg)
                skip = f.consumed - pos
                f.consumed = pos + msg.nmsg
                self._tell(x2_gen.UARecordsMsg(request_id=f.rid, skip=skip, txnmsg=self._appmsg_in_txn(frame)))

    def _gu_gap(self, msg, frame):
        """GapMsg (In_GapMsg): [BEG, END) under a carried fetch holds no record
        for its reader, since retention freed it or the reader may not read its
        keys.  The app hears UAGapMsg, and a position consumed inside the gap
        moves to END.  A gap of a fetch the x2cli library aborted is dropped, and one
        under no fetch is a protocol error."""
        key = _rid_key(msg.request_id)
        f = self.fetches.get(key)
        if f is None and key in self.aborted:
            return
        if f is None:
            raise _ProtocolError('gap for no fetch')
        beg = msg.beg.value
        end = msg.end.value
        self._tell(x2_gen.UAGapMsg(request_id=f.rid, stream_id=_sid(msg.stream_id.value),
                                     beg=beg, end=end))
        if beg <= f.consumed < end:
            f.consumed = end

    # ------------------------------------------------------------------
    # errors, ends and pass-through

    def _gu_error(self, msg, frame):
        """GUErrorMsg: it reaches the app as UAGwErrorMsg, with these
        exceptions.  One under the default id on a logged-in connection with a
        sync out refuses the oldest sync (_sync_refused).  One under a reopen of
        the x2cli library's reaches every holder of the reopened role, naming the stream:
        each open under its own id, and the owed close under the default id
        when it holds the role; the reopen's end settles the refusal.  One
        under a reopen with Request_timeout refuses nothing and reaches no
        one, and the reopen's end opens the role again.  One
        under another id of the x2cli library's goes out under the default request id,
        so no x2cli id reaches the app.  One that refuses a carried fetch ends
        it; when the app's abort is out, the abort's answer still follows and
        is dropped.  One under a fetch the x2cli library aborted is that fetch's own end
        and reaches the app as nothing.  A connect refused for a bad signature
        or filesystem ends the x2cli library for that reason after the report."""
        rid = msg.request_id
        key = _rid_key(rid)
        reason = msg.reason.value
        sid = _NONE_SID
        default = rid.proc_id.value == 0 and rid.value == _DEFAULT_RID
        if key in self.aborted:
            self.aborted[key] = True
            return
        if rid.proc_id.value == self.proc_id and metric_id_q(rid.value):
            # a refusal of a metric definition, live or retired: the app hears it under the
            # definition's id, and it ends neither the client nor a checkpoint
            self._tell(x2_gen.UAGwErrorMsg(request_id=_rid_copy(rid), stream_id=_sid(sid),
                                             reason=x2_gen.Reason(reason), text=bytes(msg.text)))
            return
        if default and self.phase == _READY and self.syncs_out:
            self._sync_refused(msg)
            return
        if (rid.proc_id.value == self.proc_id and rid.value in self.reopens
                and reason == x2_gen.Reason_Request_timeout):
            # the reopen timed out, as one does while a restarted cluster's
            # partitions are still opening: the role stays, the app hears
            # nothing, and the reopen's end reopens the role again
            self.reopens[rid.value][6] = True
            out_rids = []
        elif rid.proc_id.value == self.proc_id and rid.value in self.reopens:
            reopen = self.reopens[rid.value]
            reopen[3] = True
            reopen[6] = True
            reopen[4] = x2_gen.Reason(reason)
            reopen[5] = bytes(msg.text)
            out_rids = self._tell_refusal(reopen[0], reopen[1], x2_gen.Reason(reason), bytes(msg.text))
            sid = reopen[0].sid
        elif rid.proc_id.value == self.proc_id and rid.value >= LIB_REQ_BASE:
            out_rids = [x2_gen.RequestId()]
        elif key in self.opens and self.opens[key].closing:
            # the app released this open, and its id is no longer the app's
            out_rids = []
        else:
            out_rids = [rid]
        for out_rid in out_rids:
            self._tell(x2_gen.UAGwErrorMsg(request_id=_rid_copy(out_rid), stream_id=_sid(sid),
                                             reason=x2_gen.Reason(reason), text=bytes(msg.text)))
        f = self.fetches.get(key)
        if f is not None and f.out:
            if f.abort_text is not None:
                self.withheld[key] = self.withheld.get(key, 0) + 1
            self._drop_fetch(f)
        if self.phase == _CONNECTING and rid.proc_id.value == 0:
            if reason in (x2_gen.Reason_Bad_signature, x2_gen.Reason_Bad_filesystem):
                self._end(reason)

    def _gu_end_request(self, msg, frame):
        """GUEndRequestMsg: a request ended.

        The end of an app's open sends UAOpenEndMsg, unless the app ended the open.  The
        open keeps its hold on every stream it answered before, including one this
        connection's answers left without its role: the gateway refused the resent open
        or no longer selects the stream, and the x2cli library reopens the role for its
        holders (_settle_roles), which sends the stream's fetch from the position
        consumed.  The end of a reopen is withheld; a reopen the gateway refused, or
        that ended with no answer at all, loses the role (_lose_role), and in the second
        case each holder of the role hears UAGwErrorMsg naming the stream first.  A
        refused write reopen drops the sync the app owes, and the app's close that
        waited behind that sync goes out at the end (_restate).  Each
        end of an open closes the streams that no open holds, as far as _maybe_close
        allows, and the end of any open or reopen, released or not, recomputes the roles
        of the held streams whose holds or answerers changed (_settle_touched).  The end
        of a carried fetch sends UAFetchEndMsg.  An end the x2cli library withholds for
        an abort that crossed its fetch's end is dropped, and so are the ends of a fetch
        the x2cli library aborted: its own end, an error or retcode 0, then the abort's
        answer, or a lone retcode 1 when the abort ended it.  Any other end reaches the
        app as UAGwMsg."""
        rid = msg.request_id
        key = _rid_key(rid)
        text = bytes(msg.text)
        if self._appmsg_end(msg):
            # the end of an appmsg ask is the x2cli library's
            pass
        elif self._metric_end(msg):
            # the answer to the metric settle request reaches the app as every end does
            self._tell(x2_gen.UAGwMsg(msg=bytes(frame)))
        elif key in self.aborted:
            # the fetch's own end comes first and the abort's answer second; an
            # end with retcode 1 is the abort ending the live fetch
            if msg.retcode == 1 or self.aborted[key]:
                del self.aborted[key]
            else:
                self.aborted[key] = True
        elif self.withheld.get(key, 0) > 0:
            self.withheld[key] -= 1
        elif rid.proc_id.value == self.proc_id and rid.value in self.reopens:
            s, role, answered, refused, why, why_text, heard = self.reopens.pop(rid.value)
            s.reopening[role] -= 1
            if self.streams.get(s.sid) is s and not heard and not answered:
                # an end with no answer and no error is a refusal too:
                # reopening again would loop while the gateway answers with
                # nothing.  An answer that granted nothing is still an answer
                why = x2_gen.Reason(x2_gen.Reason_Bad_stream_name)
                why_text = text
                for out_rid in self._tell_refusal(s, role, why, text):
                    self._tell(x2_gen.UAGwErrorMsg(request_id=_rid_copy(out_rid),
                                                     stream_id=_sid(s.sid), reason=why, text=text))
                refused = True
            if refused and self.streams.get(s.sid) is s:
                self._lose_role(s, role, why, why_text)
            # the fetch waits for the read reopen's end; a refused write reopen
            # dropped the owed sync, so the close behind it goes out now (_restate)
            if self.streams.get(s.sid) is s:
                self._restate(s)
            # the end settles its own stream, and every other one whose holds
            # or answerers changed since the last settle
            self._touch(s)
            self._settle_touched(roles_first=True)
        elif key in self.opens and self.opens[key].state == 'out':
            op = self.opens[key]
            op.state = 'ended'
            self._open_ended(op)
            if op.closing:
                # a released open could answer a role until now, so its end
                # recomputes the roles as any open's end does
                del self.opens[key]
                self._settle_touched(roles_first=False)
                return
            self._tell(x2_gen.UAOpenEndMsg(request_id=_rid_copy(op.rid), retcode=msg.retcode,
                                             text=text))
            self._settle_touched(roles_first=False)
        elif key in self.fetches and self.fetches[key].out:
            f = self.fetches[key]
            if f.abort_text is not None and msg.retcode == 0:
                self.withheld[key] = self.withheld.get(key, 0) + 1
            self._fetch_end(f, msg.retcode if f.abort_text is not None else 0, text)
        else:
            self._tell(x2_gen.UAGwMsg(msg=bytes(frame)))

    # ------------------------------------------------------------------
    # app type numbers (lib_x2cli's appmsg.cpp)

    def _appmsg_tell(self, row):
        """Tell the app that layout ROW settled (h_appmsg), once each."""
        self._tell(x2_gen.UAAppmsgMsg(schema_id=x2_gen.SchemaId(algo_gen.Uuid(row.sid)),
                                      local_type=row.local_type, cluster_type=row.type,
                                      error=row.error.encode()))

    def _appmsg_register(self, text):
        """AppmsgRegister of TEXT, the bytes of a layout."""
        msg = lib_x2prot.read_msg(lib_x2prot.get_openacr_first_row(text.decode('utf-8', 'replace')))
        if msg is None:
            return Refusal(x2_gen.Refusal_why_unknown)
        sid = lib_x2prot.get_schema_id(x2_gen.Schemakind_openacr, msg.ctype, text)
        if sid not in self.appmsg_by:
            row = _Appmsg(sid, msg.type & 0xffffffff, msg.ctype)
            self.appmsgs.append(row)
            self.appmsg_by[sid] = row
            same = self.appmsg_local.get(row.local_type)
            if row.local_type == 0 or row.local_type >= x2db_gen.Appmsg_type_first:
                # a number of the cluster's range reads back as the cluster's
                # own, and 0 marks no type, so the app's numbers lie below the
                # range
                row.error = "%s has type %d, outside the app's numbers 1 to %d" % (
                    row.ctype, row.local_type, x2db_gen.Appmsg_type_first - 1)
                self._appmsg_tell(row)
            elif same is not None:
                # the x2cli library maps each of the app's numbers to one
                # cluster number, so a second layout of the number is refused,
                # and stays out of appmsg_local, where the first one keeps
                # translating
                row.error = '%s registered type %d already, under layout %s' % (
                    same.ctype, row.local_type, lib_x2prot.schema_id_text(same.sid))
                self._appmsg_tell(row)
            else:
                self.appmsg_local[row.local_type] = row
        else:
            row = self.appmsg_by[sid]
            # a refusal of the office's is of a layout that appmsg_local
            # holds, where the x2cli library's own refusals never go
            if row.type == 0 and row.error and self.appmsg_local.get(row.local_type) is row:
                row.error = ''
                row.refusal = ''
        self._appmsg_ask_drain()
        return None

    def _appmsg_ask_drain(self):
        """Ask the office, on the connection once it has logged in, for the
        number of each registered layout that has neither a number nor a
        refusal and is not asked for yet (AppmsgAskDrain): the command appmsg
        <id> -create, under a request id of the x2cli library's."""
        if self.phase != _READY:
            return
        for row in self.appmsgs:
            if row.settled() or row.rid is not None:
                continue
            rid = self._lib_rid()
            row.rid = rid.value
            self.appmsg_req[rid.value] = row
            line = 'appmsg %s -create' % lib_x2prot.schema_id_text(row.sid)
            self._send(x2_gen.UGCmdMsg(request_id=rid, payload=line.encode()))

    # ------------------------------------------------------------------
    # the app's metrics, published through its session (lib_x2cli's metric.cpp)

    def metric_def(self, name, typ, unit, label=b''):
        """Define the metric NAME, <client>.<name> as bytes, of TYP (an x2_gen.MetricType_
        value) in UNIT (an x2_gen.Unit_ value), which the app publishes through its
        session at the gateway, and return its Metric; a NAME defined already returns
        the metric it names (MetricDef).  The gateway keeps it as
        client.<principal>.<client>.<name>.  LABEL is the metric's label tuple, printed:
        its head is the Prometheus family and each attribute a label, and empty leaves
        the metric off the /metrics page.  The call records the metric and returns; the
        definition is owed to the session and goes out once the connection is logged in,
        and again on every login.  A gateway that refuses it answers UAGwErrorMsg under
        the metric's request_id, which ends neither the client nor its checkpoint."""
        name = bytes(name)
        m = self.metrics.get(name)
        if m is None:
            m = Metric(name, typ, unit, bytes(label), self.metric_top)
            self.metric_top += 1
            self.metrics[name] = m
            self._metric_queue(m)
        return m

    def metric_set_n(self, m, value, n):
        """Set M to VALUE with N updates in all, and owe the new value to the session,
        when either differs from what M holds (MetricSetN).  A value set again before
        the loop takes the outputs replaces the one owed."""
        if not m.gone and (value != m.value or n != m.n):
            m.value = value
            m.n = n
            self._metric_queue(m)

    def metric_set(self, m, value):
        """Set M to VALUE, counting one update, when VALUE differs from the value M
        holds, since a reader learns only from a change (MetricSet)."""
        if not m.gone and value != m.value:
            self.metric_set_n(m, value, m.n + 1)

    def metric_undef(self, m):
        """Retire M and forget it (MetricUndef).  When the session holds its definition,
        the retirement goes out now; otherwise no session holds the metric, and the row
        alone goes.  A refusal of the definition that is still in flight comes back under
        M.request_id, which metric_id_q still tells from an error of the app's own."""
        if not m.gone:
            if self.metric_up and self.phase == _READY and m.def_sent:
                self._send(x2_gen.UGUndefMetricMsg(metric_index=m.index))
            m.gone = True
            self.metrics.pop(m.name, None)
            if m.queued:
                self.metric_send.remove(m)
                m.queued = False

    def metric_settle_ask(self):
        """Ask to hear that the gateway has handled every definition, value and
        retirement the app sent so far.  The request goes out behind them once the session
        holds the table, and metric_settled turns true when the gateway answers it; the
        app also hears the answer as UAGwMsg.  A refusal of a definition comes back before
        the answer, since the gateway handles a connection's messages in order.  An app
        that ends right after its last set waits for this.  Each ask covers what the app
        sent before it: an ask after an answer starts a new settle, and an ask while the
        request is in flight has another request follow its answer (_metric_end)."""
        inflight = self.metric_settle_out and not self.metric_settle_done
        self.metric_settle_owed = True
        self.metric_settle_out = inflight
        self.metric_settle_done = False
        self.metric_settle_again = inflight

    def metric_settled(self):
        """True when the app asked to settle, nothing is owed to the session, and the
        gateway answered the request."""
        return self.metric_settle_owed and self.metric_settle_done and not self.metric_send

    def _metric_queue(self, m):
        """Put M on the send list, at the end, once."""
        if not m.queued:
            m.queued = True
            self.metric_send.append(m)

    def _metric_restate(self):
        """MetricRestate: owe the whole table to the session that just logged in and
        holds none of it.  Every definition and value goes out again, in the order the
        app defined them, so the gateway's metrics resume where the last session left
        them, and a gateway that refuses the metrics past its bound refuses the same ones
        on each login.  A settle answer that came on the session that is gone is
        forgotten, and the request goes out again."""
        self.metric_send = []
        for m in self.metrics.values():
            m.def_sent = False
            m.queued = True
            self.metric_send.append(m)
        self.metric_up = True
        self.metric_settle_out = False
        self.metric_settle_done = False
        self.metric_settle_again = False

    def _metric_flush(self):
        """Send the session what the app owes it: each metric's definition, when its
        session does not hold it yet, then the metric's value when it has one, then the
        settle request the app asked for.  The loop takes the outputs after each call,
        so the values set in one call go out once."""
        if self.metric_up and self.phase == _READY:
            for m in self.metric_send:
                m.queued = False
                if not m.def_sent:
                    self._send(x2_gen.UGDefMetricMsg(
                        request_id=x2_gen.RequestId(proc_id=ams_gen.ProcId(self.proc_id),
                                                    value=m.request_id),
                        metric_index=m.index, metric_type=x2_gen.MetricType(m.typ),
                        metric_unit=x2_gen.Unit(m.unit), metric_name=m.name, label=m.label))
                    m.def_sent = True
                if m.n > 0:
                    self._send(x2_gen.UGPubMetricMsg(metric_index=m.index, vlast=m.value, n=m.n))
            self.metric_send = []
            if self.metric_settle_owed and not self.metric_settle_out:
                self._send(x2_gen.UGEndRequestMsg(request_id=x2_gen.RequestId(
                    proc_id=ams_gen.ProcId(self.proc_id), value=_METRIC_SETTLE)))
                self.metric_settle_out = True

    def _metric_end(self, msg):
        """The end MSG of a request: the answer to the settle request completes the
        settle, unless the app asked again while it was in flight: then another request
        goes out on the next flush, behind what the app sent since.  Return whether MSG
        answers the settle request."""
        ret = (msg.request_id.proc_id.value == self.proc_id
               and msg.request_id.value == _METRIC_SETTLE and self.metric_settle_out)
        if ret:
            again = self.metric_settle_again
            self.metric_settle_done = not again
            self.metric_settle_out = not again
            self.metric_settle_again = False
        return ret

    def _appmsg_login(self):
        """Ask again, on the connection that just logged in, for every layout
        with neither a number nor a refusal (AppmsgLogin).  An answer to an ask
        out on the lost connection names a request id the x2cli library no
        longer holds, and reaches the app as UAGwMsg."""
        for row in self.appmsgs:
            if row.rid is not None:
                self.appmsg_req.pop(row.rid, None)
                row.rid = None
            row.refusal = ''
        self._appmsg_ask_drain()

    def _appmsg_row(self, request_id):
        """The layout whose ask is out under REQUEST_ID, or None."""
        if request_id.proc_id.value != self.proc_id:
            return None
        return self.appmsg_req.get(request_id.value)

    def _gu_cmd_output(self, frame):
        """GUCmdOutputMsg (In_GUCmdOutputMsg): the output of an appmsg ask is the
        x2cli library's.  The command runs on the office of every node, and only
        the writer's office answers with the x2db.appmsg row of the layout's
        id, so the row gives the layout its number as it arrives, and the app
        hears UAAppmsgMsg.  A stderr line may come from any office, or from the
        gateway, ahead of the writer's row, so it settles nothing: the first one
        is kept, and the end of the command makes it the refusal when no row
        came (_appmsg_end).  Any other output is the app's, as UAGwMsg."""
        try:
            msg = x2_gen.GUCmdOutputMsg.decode(frame)
        except (ValueError, struct.error):
            msg = None
        row = self._appmsg_row(msg.request_id) if msg is not None else None
        if row is None:
            self._tell(x2_gen.UAGwMsg(msg=bytes(frame)))
            return
        logcat = bytes(msg.logcat).decode('utf-8', 'replace')
        text = bytes(msg.text).decode('utf-8', 'replace')
        for line in text.split('\n'):
            line = line[:-1] if line.endswith('\r') else line
            tup = algo_lib.Tuple.read(line)
            if logcat == 'stderr' and line and not row.refusal:
                row.refusal = line
            elif logcat != 'stderr' and tup.head == 'x2db.appmsg' and row.type == 0 \
                    and tup.get('appmsg') == lib_x2prot.schema_id_text(row.sid):
                row.type = lib_x2prot.read_appmsg_type(tup.get('type'))
                if row.type:
                    self.appmsg_type[row.type] = row
                    self._appmsg_tell(row)

    def _appmsg_end(self, msg):
        """The end MSG of a request (AppmsgEnd), and whether it ends an appmsg
        ask: a layout that got no number by then is refused, with the first
        stderr line of the command."""
        row = self._appmsg_row(msg.request_id)
        if row is not None:
            self.appmsg_req.pop(row.rid, None)
            row.rid = None
            if not row.settled():
                row.error = row.refusal or 'the office gave the layout no type number'
                self._appmsg_tell(row)
        return row is not None

    def _appmsg_out_ok(self, recs):
        """Whether every app message among the frames RECS has its number
        (AppmsgOut with apply false).  A message sent under the app's own number
        would stay on the stream under a number another app may use."""
        for rec in recs if self.appmsg_local else ():
            at = _outermost_at(rec, 0)
            row = self.appmsg_local.get(_HDR.unpack_from(rec, at)[0])
            if row is not None and row.type == 0:
                return False
        return True

    def _appmsg_out(self, rec):
        """REC, one frame of a publish, with the cluster's number (AppmsgOut
        with apply true): its outermost app message takes the number the office
        gave its layout.  The app's bytes keep its own numbers."""
        if not self.appmsg_local:
            return rec
        at = _outermost_at(rec, 0)
        row = self.appmsg_local.get(_HDR.unpack_from(rec, at)[0])
        if row is None or row.type == 0:
            return rec
        buf = bytearray(rec)
        struct.pack_into('<I', buf, at, row.type)
        return bytes(buf)

    def _appmsg_in_payload(self, buf, at, end):
        """Give each message in BUF from offset AT to END, the messages of a
        record back to back, the app's own number, in place (AppmsgInOne)."""
        while end - at >= 8:
            _, length = _HDR.unpack_from(buf, at)
            if length < 8 or at + length > end:
                break
            leaf = _outermost_at(buf, at)
            typ = _HDR.unpack_from(buf, leaf)[0]
            row = self.appmsg_type.get(typ) if typ >= x2db_gen.Appmsg_type_first else None
            if row is not None:
                struct.pack_into('<I', buf, leaf, row.local_type)
            at += length

    def _appmsg_in_txn(self, frame):
        """FRAME, a Txnmsg, as bytes with the app's own numbers (AppmsgIn)."""
        frame = bytes(frame)
        if not self.appmsg_type or len(frame) < 64:
            return frame
        buf = bytearray(frame)
        self._appmsg_in_payload(buf, 64, min(_HDR.unpack_from(buf)[1], len(buf)))
        return bytes(buf)

    def _gu_query_rec(self, frame):
        """GUQueryRecMsg: an answer to a query reaches the app as UAGwMsg, with
        the app's own numbers in each of its records (AppmsgIn)."""
        buf = bytearray(frame)
        try:
            msg = x2_gen.GUQueryRecMsg.decode(frame)
        except (ValueError, struct.error):
            msg = None
        if self.appmsg_type and msg is not None:
            rec_at = len(buf) - len(msg.rec)
            at = rec_at
            while len(buf) - at >= 8:
                typ, length = _HDR.unpack_from(buf, at)
                if length < 8 or at + length > len(buf):
                    break
                if typ == x2_gen.Txnmsg.TYPE and length >= 64:
                    self._appmsg_in_payload(buf, at + 64, at + length)
                at += length
        self._tell(x2_gen.UAGwMsg(msg=bytes(buf)))

    def _app_stream(self, sid):
        """The held stream SID as the app may name it, or None: a stream the
        x2cli library keeps with no hold and no role is unknown to the app."""
        s = self.streams.get(sid)
        if s is not None and not (s.holders or s.write or s.read):
            s = None
        return s

    def _tell_refusal(self, s, role, reason, text):
        """Tell the write holders of stream S that the gateway refused the
        reopen of ROLE, for REASON with TEXT, when ROLE is the write role
        (UAWriteEndMsg why refused), and return the ids the refusal is told under as
        UAGwErrorMsg: each read open when ROLE is the read role, then the default
        id when the owed close holds the role."""
        if role == _WRITE:
            self._tell_write_end(s, x2_gen.UAWriteEndMsg_why_refused, reason=reason, text=text)
            rids = []
        else:
            rids = [o.rid for o in s.holders if _role(o.mode) == role]
        if s.close_owed and (s.write if role == _WRITE else s.read):
            rids.append(x2_gen.RequestId())
        return rids

    def _holds(self, s, role):
        """Whether a holder holds stream S through ROLE: an open of that role,
        or the owed close while the x2cli library holds the role."""
        if any(_role(op.mode) == role for op in s.holders):
            return True
        return s.close_owed and (s.write if role == _WRITE else s.read)

    def _held(self, s):
        """Whether any holder holds stream S."""
        return self._holds(s, _WRITE) or self._holds(s, _READ)

    def _could_answer(self, s, role):
        """Whether an open or reopen that could answer ROLE of stream S is out:
        a reopen of that role of S, or an open of that role, released or not,
        whose end has not arrived, or one waiting for the login to go out.  The
        x2cli library counts both, per role and per stream: after a reconnect every held
        stream has a reopen out, and a scan of the opens and the reopens per
        stream would make a settle cost the streams times the requests out."""
        return self.nanswer[role] > 0 or s.reopening[role] > 0

    def _open_drop(self, op):
        """Forget the app's open OP, so its id is free again."""
        if op.state in ('out', 'pending'):
            self._open_ended(op)
        self.opens.pop(_rid_key(op.rid), None)

    def _settle_roles(self, s):
        """Recompute held stream S's roles from its holders at the end of an
        open or reopen (GwReconcile, ReopenHold).  A role that is open on the
        connection, or that an open or reopen out could answer, waits.  Any
        other role is opened again when an open holds the stream through it,
        and lapses otherwise; a lapsed write role takes the owed sync and the
        stall mark with it."""
        for role in (_WRITE, _READ):
            held = s.write if role == _WRITE else s.read
            if role not in s.up and (self._holds(s, role) or held) and self._waits_on_open(s, role):
                # only an open of the app could answer the role: the end of
                # the last such open settles it
                self._wait(s)
            if role in s.up or self._could_answer(s, role):
                continue
            if self._holds(s, role):
                self._send_reopen(s, role)
            elif role == _WRITE and s.write:
                self._drop_write(s)
            elif role == _READ:
                s.read = False

    def _lose_role(self, s, role, reason=None, text=b''):
        """The gateway refused the reopen of ROLE on held stream S: the x2cli library
        no longer holds that role, and the opens that held the stream through
        it release their hold (FOpenstream.refused), and so does the owed close,
        which is complete when it holds nothing more.  With no read holder left
        the stream's fetch belongs to nobody: the x2cli library aborts it on the gateway
        when it is out, withholding the gateway's end, and ends it to the app
        with retcode 1, so whatever still arrives for it is dropped.  A stream
        left with no holder is settled (_maybe_close)."""
        self._act('LoseRole', sid=s.sid, role=role)
        if role == _WRITE:
            self._drop_write(s, reason, text)
        else:
            s.read = False
        for op in [o for o in s.holders if _role(o.mode) == role]:
            s.holders.remove(op)
            op.streams.remove(s)
        self._touch(s)
        self._complete_close(s)
        f = s.fetch
        if role == _READ and f is not None and not self._holds(s, _READ):
            if f.out and self.phase == _READY:
                # one abort per fetch: when the app's is already out, its
                # answer serves as this one's
                self.aborted[_rid_key(f.rid)] = False
                if f.abort_text is None:
                    self._send(x2_gen.UGEndRequestMsg(request_id=_rid_copy(f.rid), text=b''))
            self._fetch_end(f, 1, b'')
        # the gateway acted last on the holds, so the x2cli library's own close is
        # quiet until the app releases or closes again
        s.quiet = True
        self._maybe_close(s)

    def _send_raw(self, inner):
        """Send (out_WriteReserve of a raw message): send the x2 message INNER as
        it is.  It needs a logged-in connection.  A message that is not one
        whole frame is refused as unknown, and one the x2cli library sends
        itself as reserved."""
        frames = _split(inner)
        ret = None
        if not frames or len(frames) != 1:
            ret = Refusal(x2_gen.Refusal_why_unknown)
        elif _HDR.unpack_from(inner)[0] in _X2CLI_SENDS:
            ret = Refusal(x2_gen.Refusal_why_reserved)
        elif self.phase != _READY:
            ret = Refusal(x2_gen.Refusal_why_not_open)
        else:
            self.out.append(inner)
        return ret


# The codec of each gateway message type the x2cli library consumes.
_GW_CODEC = {
    x2_gen.GUConnectMsg.TYPE: x2_gen.GUConnectMsg,
    x2_gen.GUAuthMsg.TYPE: x2_gen.GUAuthMsg,
    x2_gen.HbMsg.TYPE: x2_gen.HbMsg,
    x2_gen.GUOpenStreamResponseMsg.TYPE: x2_gen.GUOpenStreamResponseMsg,
    x2_gen.GUCloseStreamMsg.TYPE: x2_gen.GUCloseStreamMsg,
    x2_gen.GUAckMsg.TYPE: x2_gen.GUAckMsg,
    x2_gen.GUSyncMsg.TYPE: x2_gen.GUSyncMsg,
    x2_gen.GUPubcreditMsg.TYPE: x2_gen.GUPubcreditMsg,
    x2_gen.Txnmsg.TYPE: x2_gen.Txnmsg,
    x2_gen.GapMsg.TYPE: x2_gen.GapMsg,
    x2_gen.GUErrorMsg.TYPE: x2_gen.GUErrorMsg,
    x2_gen.GUEndRequestMsg.TYPE: x2_gen.GUEndRequestMsg,
}

# The X2 wrappers an app message may ride inside: each carries one message, its
# last member.
_WRAPPER = {
    x2_gen.KeyedMsg.TYPE: x2_gen.KeyedMsg,
    x2_gen.EventTimeMsg.TYPE: x2_gen.EventTimeMsg,
    x2_gen.HeadersMsg.TYPE: x2_gen.HeadersMsg,
}

# The x2 messages the x2cli library sends itself, which a Send may not carry.
_X2CLI_SENDS = frozenset((
    x2_gen.UGConnectMsg.TYPE, x2_gen.UGAuthMsg.TYPE, x2_gen.HbMsg.TYPE,
    x2_gen.UGOpenStreamMsg.TYPE, x2_gen.UGCloseStreamMsg.TYPE, x2_gen.UGPubMsg.TYPE,
    x2_gen.Seqmsg.TYPE, x2_gen.UGSyncMsg.TYPE, x2_gen.UGPubcreditMsg.TYPE,
    x2_gen.UGFetchMsg.TYPE, x2_gen.UGEndRequestMsg.TYPE,
))
