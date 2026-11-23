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
# Target: pylib_x2cli (custom) -- The pure-Python client of X2: the x2cli library, its loop, its tools and its tests
# Source: py/examples/schema.py
#

"""Give a stream's records a schema, with the py/x2 client.

The program registers an Avro schema on /sys/schema, publishes fills encoded
by it on a stream, and reads the stream back, decoding each record into a
Fill.  It leaves once every fill it published came back.

Writing /sys/schema takes a grant that root holds,
so --token is root's token; for a local X2,
x2cfg -token -user:root prints it.

An Avro record carries its values and no field names.  Each record names its
schema by an id instead: 16 bytes of the SHA-256 of the schema's kind, name and
text, which lib_x2prot.get_schema_id computes.  The cluster keeps every schema on /sys/schema under its id, and a reader
looks the id up to decode a record.  A producer therefore publishes a record
only once the schema it names is committed, and the program goes through four
steps, each started by the event that ends the one before:

0. create the stream of fills, which leaves a stream that exists as it is;
1. open /sys/schema, publish the schema keyed by its id, and read the stream
   at the cluster's acklevel, which delivers only committed records;
2. once the schema comes back on that read, open the stream of fills, read it
   from the start, and publish the fills;
3. print each record the read delivers, and leave once every fill came back.

The program computes the id and encodes the Avro itself, since the client
library knows nothing of schemas.  Registering the same text again gives the
same id and changes nothing.
"""

import argparse
import collections
import os
import struct
import sys

# py/, which holds the x2 package and the gen package of its codecs
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import lib_x2prot  # noqa: E402
import x2  # noqa: E402
from gen import algo_gen, x2_gen  # noqa: E402

# The schema of a Fill, in the compact JSON that x2write registers, so both
# register the same text under the same id.
FILL_SCHEMA = (b'{"type":"record","name":"Fill","fields":[{"name":"symbol","type":"string"},'
               b'{"name":"qty","type":"int"},{"name":"price","type":"double"}]}')

# One trade, the Python value of a record of FILL_SCHEMA.
Fill = collections.namedtuple('Fill', 'symbol qty price')

# The records the program publishes.
FILLS = [
    Fill('ACME', 100, 12.5),
    Fill('ACME', 40, 12.75),
    Fill('INIT', 7, 101.25),
]


class Writer:
    """The program's state, which only its handlers touch.

    STREAM is the stream of fills.  ID is the id of FILL_SCHEMA and SCHEMA_REC
    the record that registers it.  ACKLEVEL is the acklevel the cluster
    promises, from AuthOk.  ADMIN creates the stream of fills under CREATE_RID.
    SCHEMA_SID is /sys/schema's id once it opened, and
    COMMITTED says the schema came back on the read at that acklevel.  SID is
    the stream's id once it opened, and HISTORY its eof at that first answer: a
    record below it is history.  NEXT is the seqno of the next fill.  UNSENT
    holds the fills not published yet, and PENDING the fills published and not
    yet back."""

    def __init__(self, stream):
        self.stream = stream
        self.id = lib_x2prot.get_schema_id(x2_gen.Schemakind_avsc, '', FILL_SCHEMA)
        self.schema_rec = schema_record(self.id, FILL_SCHEMA)
        self.out = sys.stdout
        self.acklevel = 0
        self.admin = x2.Admin()
        self.create_rid = None
        self.open_schema_rid = None
        self.fetch_schema_rid = None
        self.schema_sid = None
        self.committed = False
        self.open_rid = None
        self.fetch_rid = None
        self.sid = None
        self.history = 0
        self.next = 0
        self.unsent = []
        self.pending = []

    def handle(self, c, e):
        """Take one event of the client."""
        for end in self.admin.handle(e):
            self.created(c, end)
        if isinstance(e, x2.AuthOk):
            self.acklevel = e.acklevel
            if self.create_rid is None:
                self.create_rid = c.rid()
                ref = self.admin.create_stream(c, self.create_rid, self.stream)
                if ref is not None:
                    raise x2.Refused('the client refused the create: %s'
                                     % x2_gen.Refusal_why_Print(ref.why))
        elif isinstance(e, x2.Opened) and e.rid == self.open_schema_rid:
            self.schema_opened(c, e)
        elif isinstance(e, x2.Opened) and e.rid == self.open_rid:
            self.stream_opened(c, e)
        elif isinstance(e, x2.Records) and e.rid == self.fetch_schema_rid:
            for rec in e.messages(self.schema_sid):
                self.schema_commit_maybe(c, rec.data)
        elif isinstance(e, x2.Records) and e.rid == self.fetch_rid:
            self.fills(c, e)
        elif isinstance(e, x2.PubRoom) and e.sid == self.sid:
            self.publish(c)
        elif isinstance(e, x2.WriteEnd):
            raise x2.Refused('the gateway took a write role: %s' % (e.text or e.closereason))
        elif isinstance(e, x2.FetchEnd):
            raise x2.Refused('the read ended: %s' % (e.text or e.retcode))
        elif isinstance(e, x2.GwError):
            raise x2.Refused('the gateway refused: %s' % e.text)

    def created(self, c, end):
        """The create of the stream of fills ended.  A create that a lost
        connection ended goes again at the next login, and one that succeeds
        opens /sys/schema, which the x2cli library opens again after a lost
        connection."""
        if isinstance(end.err, x2.AdminLost):
            self.create_rid = None
        elif end.err is not None:
            raise end.err
        else:
            self.open_schema_rid = c.rid()
            c.open(self.open_schema_rid, '/sys/schema', 'lane')

    def schema_opened(self, c, e):
        """/sys/schema opened.  The first answer reads the stream from its eof at
        the cluster's acklevel, so the read delivers a record only once the
        cluster holds it committed.  Until the schema comes back, every answer
        publishes it at the eof, again after a lost connection: a second copy is
        the same bytes under the same key, so it changes nothing."""
        if self.schema_sid is None:
            self.schema_sid = e.sid
            self.fetch_schema_rid = c.rid()
            c.fetch(self.fetch_schema_rid, self.schema_sid, e.eof, x2.TAIL,
                    x2.fetch_flags(acklevel=self.acklevel))
        if not self.committed:
            c.publish(self.schema_sid, e.eof, [self.schema_rec])

    def schema_commit_maybe(self, c, data):
        """Take a record DATA of the read of /sys/schema.  The first record equal
        to the program's own schema record says the schema is committed, and the
        program opens the stream of fills."""
        if not self.committed and data == self.schema_rec:
            self.committed = True
            self.out.write('committed\n')
            self.open_rid = c.rid()
            c.open(self.open_rid, self.stream, 'lane')

    def stream_opened(self, c, e):
        """The stream of fills opened.  The first answer reads the stream from
        position 0 and follows its tail, and encodes the fills.  Every answer
        publishes what waits, from the eof: a fill sent before a lost connection
        may not have landed, so it goes again."""
        if self.sid is None:
            self.sid = e.sid
            self.history = e.eof
            self.fetch_rid = c.rid()
            c.fetch(self.fetch_rid, self.sid, 0, x2.TAIL, x2.fetch_flags(acklevel=1))
            self.unsent = [avro_record(self.id, encode_fill(f)) for f in FILLS]
        self.next = e.eof
        self.unsent = self.pending + self.unsent
        self.pending = []
        self.publish(c)

    def fills(self, c, e):
        """Print each message of a record of the stream of fills, and leave once
        every fill the program published came back."""
        for rec in e.messages(self.sid):
            self.print_record(rec.data)
            # a record at or past the history equal to the oldest pending fill
            # is the program's own coming back
            if rec.seq >= self.history and self.pending and rec.data == self.pending[0]:
                self.pending.pop(0)
        self.out.flush()
        if self.sid is not None and not self.unsent and not self.pending:
            c.leave()

    def publish(self, c):
        """Publish the fills that wait, from the next seqno.  Pubcredit may take
        some of them only, and PubRoom then publishes the rest."""
        if self.sid is None or not self.unsent:
            return
        ref = c.publish(self.sid, self.next, self.unsent)
        nsent = len(self.unsent)
        if ref is not None and ref.why in (x2_gen.Refusal_why_no_room, x2_gen.Refusal_why_not_open):
            nsent = ref.seq - self.next
        elif ref is not None:
            raise x2.Refused('the client refused the publish: %s'
                             % x2_gen.Refusal_why_Print(ref.why))
        self.pending += self.unsent[:nsent]
        del self.unsent[:nsent]
        self.next += nsent

    def print_record(self, data):
        """Print one record DATA of the stream: a Fill when it is an Avro record
        of FILL_SCHEMA, and its length otherwise."""
        try:
            msg = x2_gen.AvroMsg.decode(data)
        except ValueError:
            self.out.write('other len:%d\n' % len(data))
            return
        if bytes(msg.schema.value.value) != self.id:
            self.out.write('other schema:%s\n' % lib_x2prot.schema_id_text(bytes(msg.schema.value.value)))
            return
        try:
            f = decode_fill(bytes(msg.data))
        except ValueError as err:
            self.out.write('bad fill: %s\n' % err)
            return
        self.out.write('fill symbol:%s qty:%d price:%s\n' % (f.symbol, f.qty, format_double(f.price)))


def frame(msg):
    """Return the generated message MSG in its wire form."""
    buf = bytearray(msg.size())
    msg.encode_into(buf)
    return bytes(buf)


def schema_record(sid, text):
    """Return the record that registers schema TEXT under the id SID: a
    KeyedMsg keyed by the id's text, holding the SchemaMsg."""
    schema = x2_gen.SchemaMsg(kind=x2_gen.Schemakind(x2_gen.Schemakind_avsc), name=b'', text=text)
    return frame(x2_gen.KeyedMsg(key=lib_x2prot.schema_id_text(sid).encode(), payload=frame(schema)))


def avro_record(sid, body):
    """Return the record that carries the Avro body BODY of the schema SID."""
    return frame(x2_gen.AvroMsg(schema=x2_gen.SchemaId(algo_gen.Uuid(sid)), data=body))


def append_long(out, n):
    """Append N to the bytearray OUT as Avro writes an int or a long: zigzag,
    then a varint of seven bits a byte, low bits first."""
    zz = ((n << 1) ^ (n >> 63)) & 0xFFFFFFFFFFFFFFFF
    while zz >= 0x80:
        out.append((zz & 0x7F) | 0x80)
        zz >>= 7
    out.append(zz)


def read_long(body, pos):
    """Return the Avro int or long at POS of BODY, and the position past it."""
    zz = 0
    shift = 0
    while True:
        if pos >= len(body) or shift > 63:
            raise ValueError('varint runs past the record')
        b = body[pos]
        pos += 1
        zz |= (b & 0x7F) << shift
        shift += 7
        if b < 0x80:
            return (zz >> 1) ^ -(zz & 1), pos


def encode_fill(f):
    """Return the Avro binary encoding of the Fill F, field by field in the
    schema's order: a string is its length and its bytes, an int a zigzag
    varint, and a double 8 bytes little-endian."""
    out = bytearray()
    symbol = f.symbol.encode()
    append_long(out, len(symbol))
    out += symbol
    append_long(out, f.qty)
    out += struct.pack('<d', f.price)
    return bytes(out)


def decode_fill(body):
    """Return the Fill that the Avro body BODY encodes."""
    n, pos = read_long(body, 0)
    if n < 0 or pos + n > len(body):
        raise ValueError('symbol runs past the record')
    symbol = body[pos:pos + n].decode()
    qty, pos = read_long(body, pos + n)
    if not -2**31 <= qty < 2**31:
        raise ValueError('qty is not an int')
    if len(body) - pos != 8:
        raise ValueError('price is not a double')
    (price,) = struct.unpack('<d', body[pos:])
    return Fill(symbol, qty, price)


def format_double(d):
    """Return D in its shortest decimal form with no trailing .0.  For the
    prices this program publishes, it matches what the Go example prints."""
    r = repr(d)
    return r[:-2] if r.endswith('.0') else r


def main():
    """Parse the command line, register the schema, publish and read the
    fills, and return the exit code."""
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('-gw', '--gw', required=True,
                        help='gateway x2 port, host:port or :port on this host')
    parser.add_argument('-stream', '--stream', default='/public/fills', help='the stream of fills')
    parser.add_argument('-token', '--token', default=None, help="root's bearer token")
    args = parser.parse_args()
    w = Writer(args.stream)
    print('schema %s' % lib_x2prot.schema_id_text(w.id), flush=True)
    try:
        x2.run(x2.Options(args.gw, token=args.token), w.handle)
    except x2.X2Error as e:
        print('schema: %s' % e, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
