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
# Source: py/x2/events.py
#

"""The events the loop hands to the app's handler, one class per UA event of the
x2cli contract (txt/x2/x2cli.md), and the messages a record carries.

A request id appears as its integer value, the value the app picked for the
request with Client.rid, and as None when the event answers no request (the
default request id, proc 0).  A stream id appears as its integer value, the
value an Opened gave, and as None for the null id.  Text is a str.  The loop
adds what it knows of the transport: the gateway address of a login and of a
lost connection, and the socket's error text.
"""

import struct

from gen import x2_gen

from .x2cli import SEQ_NONE, stream_seq

# The end of a fetch that reads the live tail: SEQ_NONE, the absent position a
# record carries on an axis it has none on.
TAIL = SEQ_NONE

_HDR = struct.Struct('<II')
_NONE_SID = x2_gen.StreamId().value


class Rec:
    """One message of a record: its position on the stream, partition or lane
    that the fetch reads, its position on the partition, the time the
    sequencer stamped on its record and its event time (event_time), the payload whole, and
    DATA, which is the data of an x2.RawMsg and any other payload whole.
    PART_SEQ is SEQ_NONE when the record has no position on the partition axis.
    STREAM_ID, SRC and EPOCH are the record's: the id naming its three axes,
    the source process, and the partition epoch it was sequenced in."""

    __slots__ = ('seq', 'part_seq', 'seq_time', 'event_time', 'payload', 'data',
                 'stream_id', 'src', 'epoch')

    def __init__(self, seq, part_seq, seq_time, event_time, payload, stream_id=None,
                 src=0, epoch=0):
        self.seq = seq
        self.part_seq = part_seq
        self.seq_time = seq_time
        self.event_time = event_time
        self.payload = payload
        self.data = _data(payload)
        self.stream_id = stream_id
        self.src = src
        self.epoch = epoch


def raw(data):
    """DATA as the frame of one x2.RawMsg, the record a producer of plain bytes
    publishes."""
    msg = x2_gen.RawMsg(data=data)
    buf = bytearray(msg.size())
    msg.encode_into(buf)
    return bytes(buf)


def msg_type(payload):
    """The message type of the framed message at the head of PAYLOAD, or 0 for a
    payload too short to carry a header."""
    return _HDR.unpack_from(payload)[0] if len(payload) >= _HDR.size else 0


def _data(payload):
    """The data of an x2.RawMsg at the head of PAYLOAD, and PAYLOAD whole when it
    is anything else."""
    if msg_type(payload) == x2_gen.RawMsg.TYPE:
        try:
            return bytes(x2_gen.RawMsg.decode(payload).data)
        except ValueError:
            pass
    return payload


def _seq_add(seq, k):
    """SEQ advanced by K, leaving an absent position absent.  A record states a
    position on each axis it has one on, and the axes it has none on carry the
    absent value, which counting from would name a real position."""
    return seq if seq == SEQ_NONE else seq + k


def event_time(msg, dflt):
    """The event time of the stored message MSG, a memoryview: the one its
    x2.EventTimeMsg carries, under its key when it is keyed, else DFLT
    (x2::GetEventTime)."""
    body = msg
    ret = dflt
    try:
        if len(msg) >= 8 and _HDR.unpack_from(msg)[0] == x2_gen.KeyedMsg.TYPE:
            body = x2_gen.KeyedMsg.decode(msg).payload
        if len(body) >= 8 and _HDR.unpack_from(body)[0] == x2_gen.EventTimeMsg.TYPE:
            ret = x2_gen.EventTimeMsg.decode(body).event_time.value
    except (ValueError, struct.error):
        ret = dflt
    return ret


def _messages(txnmsg, skip, sid):
    """The messages [SKIP, nmsg) of the x2.Txnmsg frame TXNMSG as Rec values,
    with positions on the axis that stream id value SID names, or on the
    record's stream when SID is None.  The first message takes the record's
    position there (stream_seq), the position a fetch of SID consumes it
    from."""
    txn = x2_gen.Txnmsg.decode(txnmsg)
    first = txn.stream_seq.value if sid is None else stream_seq(txn, sid)
    part = txn.part_seq.value
    rest = (txn.stream_id.value, txn.src, txn.epoch)
    out = []
    pos = 0
    payload = txn.payload
    view = memoryview(payload)
    n = len(payload)
    k = 0
    while pos + 8 <= n:
        _, length = _HDR.unpack_from(payload, pos)
        if length < 8 or pos + length > n:
            break
        if k >= skip:
            seq = SEQ_NONE if first == SEQ_NONE else first + k
            msg = view[pos:pos + length]
            out.append(Rec(seq, _seq_add(part, k), txn.seq_time.value, event_time(msg, txn.event_time.value),
                           bytes(msg), *rest))
        pos += length
        k += 1
    return out


class Event:
    """The base of every event.  Printing one names its kind and fields."""

    __slots__ = ()
    kind = ''

    def __repr__(self):
        fields = ', '.join('%s=%r' % (k, getattr(self, k)) for k in self.__slots__)
        return '%s(%s)' % (type(self).__name__, fields)


class AuthOk(Event):
    """The connection logged in, the first time and after every reconnect.
    USER is the principal, CLUSTERNAME the cluster's nickname, ACKLEVEL the
    acklevel the cluster promises, and HBTIMEOUT the idle drop the gateway
    granted in seconds.  ADDR is the (host, port) the loop dialed.  State again
    whatever belongs to the session, such as in-order delivery or a watch, on
    every AuthOk."""

    __slots__ = ('user', 'clustername', 'acklevel', 'hbtimeout', 'addr')
    kind = 'authok'

    def __init__(self, user, clustername, acklevel, hbtimeout, addr=None):
        self.user = user
        self.clustername = clustername
        self.acklevel = acklevel
        self.hbtimeout = hbtimeout
        self.addr = addr


class Opened(Event):
    """Open RID answered one stream.  SID is its id: a stream's id with the
    lane taken off, the same across reopens, or a partition or lane id.  EOF is
    where a producer publishes or replays from; BEG and PART_BEG are where a
    reader starts, on the stream and on the partition; SINGLE says BEG names one
    message.  NAME is the stream's resolved name.  WRITE says the answer is of
    the write role: the open's mode is not read.  It comes again after every
    reconnect, with the eof the cluster holds then, and REOPEN set: the open
    held the stream before."""

    __slots__ = ('rid', 'sid', 'eof', 'beg', 'part_beg', 'single', 'name', 'reopen', 'write')
    kind = 'opened'

    def __init__(self, rid, sid, eof, beg, part_beg, single, name, reopen=False, write=False):
        self.rid = rid
        self.sid = sid
        self.eof = eof
        self.beg = beg
        self.part_beg = part_beg
        self.single = single
        self.name = name
        self.reopen = reopen
        self.write = write


class OpenEnd(Event):
    """Open RID ended; RETCODE and TEXT are the gateway's.  A stream it
    refused came before as GwError."""

    __slots__ = ('rid', 'retcode', 'text')
    kind = 'openend'

    def __init__(self, rid, retcode, text):
        self.rid = rid
        self.retcode = retcode
        self.text = text


class Records(Event):
    """Fetch RID delivered one record.  TXN is the whole x2.Txnmsg frame as the
    gateway sent it, and SKIP counts its leading messages the fetch had already
    delivered: a fetch sent again from the middle of a record of several
    messages gets the whole record again.

    messages(sid) returns the messages [SKIP, nmsg) of the record, each a Rec
    with its position on the axis that SID names (the stream, partition or lane
    id the fetch reads), its payload and its record's carrier fields.  With no
    SID the positions are on the record's stream.  Iterating the event yields
    messages()."""

    __slots__ = ('rid', 'skip', 'txn')
    kind = 'records'

    def __init__(self, rid, skip, txn):
        self.rid = rid
        self.skip = skip
        self.txn = txn

    def messages(self, sid=None):
        return _messages(self.txn, self.skip, sid)

    def __iter__(self):
        return iter(self.messages())

    def __repr__(self):
        return 'Records(rid=%r, skip=%r, %d bytes)' % (self.rid, self.skip, len(self.txn))


class FetchEnd(Event):
    """Fetch RID ended: RETCODE 0 when its range was delivered, 1 when it ended
    early, by an abort or because its stream went.  TEXT is the gateway's or
    the abort's."""

    __slots__ = ('rid', 'retcode', 'text')
    kind = 'fetchend'

    def __init__(self, rid, retcode, text):
        self.rid = rid
        self.retcode = retcode
        self.text = text


class Gap(Event):
    """The positions [BEG, END) of SID that fetch RID reads hold no record for
    its reader, since retention freed them or the reader may not read their
    keys, and the fetch goes on from END."""

    __slots__ = ('rid', 'sid', 'beg', 'end')
    kind = 'gap'

    def __init__(self, rid, sid, beg, end):
        self.rid = rid
        self.sid = sid
        self.beg = beg
        self.end = end


class SyncEnd(Event):
    """The sync of SID ended, once for every sync the x2cli library accepted.
    WHY is one of the x2_gen.UASyncEndMsg_why_* values: answered when the
    cluster holds the stream up to EOF, every record sent before the sync
    included; refused, role_ended or x2cli_ended otherwise, with the gateway's
    REASON and TEXT when it gave one."""

    __slots__ = ('sid', 'eof', 'why', 'reason', 'text')
    kind = 'syncend'

    def __init__(self, sid, eof, why=0, reason=0, text=''):
        self.sid = sid
        self.eof = eof
        self.why = why
        self.reason = reason
        self.text = text


class WriteEnd(Event):
    """The write role of open RID on SID ended without the app asking.  WHY is
    one of the x2_gen.UAWriteEndMsg_why_* values: closed, the gateway closed
    the stream for the x2 Closereason CLOSEREASON, or refused, the gateway
    refused the write reopen for REASON with TEXT."""

    __slots__ = ('rid', 'sid', 'why', 'closereason', 'reason', 'text')
    kind = 'writeend'

    def __init__(self, rid, sid, why, closereason, reason, text):
        self.rid = rid
        self.sid = sid
        self.why = why
        self.closereason = closereason
        self.reason = reason
        self.text = text


class Closed(Event):
    """SID closed.  REASON is the x2 Closereason: userreq answers the app's
    close, and preempted is the gateway taking the stream.  The x2cli library
    no longer holds the stream."""

    __slots__ = ('sid', 'reason')
    kind = 'closed'

    def __init__(self, sid, reason):
        self.sid = sid
        self.reason = reason


class Acked(Event):
    """Publish RID with an ack landed on SID at the positions [BEG, END)."""

    __slots__ = ('rid', 'sid', 'beg', 'end')
    kind = 'acked'

    def __init__(self, rid, sid, beg, end):
        self.rid = rid
        self.sid = sid
        self.beg = beg
        self.end = end


class Rejected(Event):
    """The gateway refused a publish on SID for REASON, an x2 Reason.  RID is
    the publish with an ack it refuses, with BEG 0, or None for a sequenced
    record, whose seqno BEG names."""

    __slots__ = ('rid', 'sid', 'beg', 'reason')
    kind = 'rejected'

    def __init__(self, rid, sid, beg, reason):
        self.rid = rid
        self.sid = sid
        self.beg = beg
        self.reason = reason


class PubRoom(Event):
    """Pubcredit has room again on SID: publish from the seqno the refusal
    named."""

    __slots__ = ('sid',)
    kind = 'pubroom'

    def __init__(self, sid):
        self.sid = sid


class Appmsg(Event):
    """A layout the app registered settled, once each: SID is the layout's id,
    16 bytes; LOCAL_TYPE the app's own type number of its message;
    CLUSTER_TYPE the number the cluster gave the layout, or 0 when it gave
    none; and ERROR, a str, why it gave none."""

    __slots__ = ('sid', 'local_type', 'cluster_type', 'error')
    kind = 'appmsg'

    def __init__(self, sid, local_type, cluster_type, error):
        self.sid = sid
        self.local_type = local_type
        self.cluster_type = cluster_type
        self.error = error


class GwError(Event):
    """The gateway reported an error under RID, for REASON (an x2 Reason) with
    TEXT.  SID names the stream a refused reopen drops, and is None
    otherwise."""

    __slots__ = ('rid', 'sid', 'reason', 'text')
    kind = 'gwerror'

    def __init__(self, rid, sid, reason, text):
        self.rid = rid
        self.sid = sid
        self.reason = reason
        self.text = text


class GwMsg(Event):
    """A gateway message the x2cli library does not consume, as the gateway
    sent it: the answers to what the app sent with Client.send."""

    __slots__ = ('msg',)
    kind = 'gwmsg'

    def __init__(self, msg):
        self.msg = msg


class Disconnected(Event):
    """The connection went, and the x2cli library dials again on its own.  ADDR
    is the (host, port) of the connection, and ERROR the socket's error text,
    empty when the gateway closed the connection or the client hung it up."""

    __slots__ = ('addr', 'error')
    kind = 'disconnected'

    def __init__(self, addr=None, error=''):
        self.addr = addr
        self.error = error


class Unreachable(Event):
    """Before the first login, every gateway of the list failed once; the
    x2cli library goes on dialing within its retry passes.  WHY says how the
    last one failed, one of the x2_gen.UAUnreachableMsg_why_* values: dial a
    failed dial, timeout a dial that timed out, lost a connection lost before
    the login.  ERROR is the socket's error text for it, or None when the loop
    knows none.  It comes at most once."""

    __slots__ = ('why', 'error')
    kind = 'unreachable'

    def __init__(self, why, error=None):
        self.why = why
        self.error = error


class Ended(Event):
    """The x2cli library ended for good, and the run returns after this event.
    REASON is the x2.Reason value that it ended for, which the Reason_*
    constants of gen.x2_gen name: Success when the app left; Gateway_unreachable
    when the dial passes ran out; Unauthorized for a refused login;
    Bad_signature or Bad_filesystem for a gateway that refused the client's
    protocol or serves another filesystem; Protocol_error for a gateway that broke the
    protocol."""

    __slots__ = ('reason',)
    kind = 'ended'

    def __init__(self, reason):
        self.reason = reason


def _rid(request_id):
    """The value of x2.RequestId REQUEST_ID, or None for one of proc 0, which
    names no request."""
    return None if request_id.proc_id.value == 0 else request_id.value


def _sid(stream_id):
    """The value of x2.StreamId STREAM_ID, or None for the null id."""
    return None if stream_id.value == _NONE_SID else stream_id.value


def _text(raw_text):
    return bytes(raw_text).decode(errors='replace')


def event(m, addr=None, error=None):
    """The event that the UA message M carries.  ADDR and ERROR are the loop's
    transport facts for it: the address of the connection that logged in or
    went, and the socket's error text of the connection that went or of the
    last failure."""
    X = x2_gen
    typ = m.TYPE
    if typ == X.UARecordsMsg.TYPE:
        ret = Records(_rid(m.request_id), m.skip, bytes(m.txnmsg))
    elif typ == X.UAAuthOkMsg.TYPE:
        ret = AuthOk(_text(m.user), _text(m.clustername), m.acklevel, m.hbtimeout, addr)
    elif typ == X.UAOpenedMsg.TYPE:
        ret = Opened(_rid(m.request_id), m.stream_id.value, m.eof, m.beg_seq, m.part_beg_seq,
                     bool(m.single), _text(m.name), bool(m.reopen), bool(m.write))
    elif typ == X.UAOpenEndMsg.TYPE:
        ret = OpenEnd(_rid(m.request_id), m.retcode, _text(m.text))
    elif typ == X.UAFetchEndMsg.TYPE:
        ret = FetchEnd(_rid(m.request_id), m.retcode, _text(m.text))
    elif typ == X.UAGapMsg.TYPE:
        ret = Gap(_rid(m.request_id), _sid(m.stream_id), m.beg, m.end)
    elif typ == X.UASyncEndMsg.TYPE:
        ret = SyncEnd(m.stream_id.value, m.eof, m.why, m.reason.value, _text(m.text))
    elif typ == X.UAWriteEndMsg.TYPE:
        ret = WriteEnd(_rid(m.request_id), m.stream_id.value, m.why, m.closereason.value,
                       m.reason.value, _text(m.text))
    elif typ == X.UAClosedMsg.TYPE:
        ret = Closed(m.stream_id.value, m.reason.value)
    elif typ == X.UAAckedMsg.TYPE:
        ret = Acked(_rid(m.request_id), m.stream_id.value, m.beg, m.end)
    elif typ == X.UARejectedMsg.TYPE:
        ret = Rejected(_rid(m.request_id), m.stream_id.value, m.beg, m.reason.value)
    elif typ == X.UAPubRoomMsg.TYPE:
        ret = PubRoom(m.stream_id.value)
    elif typ == X.UAUnreachableMsg.TYPE:
        ret = Unreachable(m.why, error or None)
    elif typ == X.UAAppmsgMsg.TYPE:
        ret = Appmsg(bytes(m.schema_id.value.value), m.local_type, m.cluster_type, _text(m.error))
    elif typ == X.UAGwErrorMsg.TYPE:
        ret = GwError(_rid(m.request_id), _sid(m.stream_id), m.reason.value, _text(m.text))
    elif typ == X.UAGwMsg.TYPE:
        ret = GwMsg(bytes(m.msg))
    elif typ == X.UADisconnectedMsg.TYPE:
        ret = Disconnected(addr, error or '')
    elif typ == X.UAEndedMsg.TYPE:
        ret = Ended(m.reason.value)
    else:
        raise ValueError('no event for UA message type %d' % typ)
    return ret
