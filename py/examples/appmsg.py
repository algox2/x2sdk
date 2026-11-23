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
# Source: py/examples/appmsg.py
#

"""Publish an app's own openacr messages, the orders of
ams.SampMengNewOrderReqMsg, and read their fields back by the message's layout.

The app numbers the message 2004, a number X2 or another app may use too, so it
registers the layout, and the cluster gives the layout a type number of its own,
from 0x80000000 up.  The client sends each order under that number and hands the
app each record under 2004 again.  The example also declares an index over the
user field, as <schemaid>/user.

    py/examples/appmsg.py -gw host:port [-stream path] [-token t]

It creates the stream when it is missing, stores and registers the layout,
declares the index, publishes three orders, reads them back, prints each order's
user, qty and symbol, and exits.  The index is declared on a stream that holds no
record yet, so run it against a fresh stream."""

import argparse
import os
import struct
import sys

# py/, which holds the x2 package and the gen package of its codecs
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import lib_x2prot  # noqa: E402
import x2  # noqa: E402
from gen import algo_gen, ams_gen, lib_x2cli_gen, x2_gen  # noqa: E402


def order(qty, price, symbol, user, ioc=False):
    """The frame of one order."""
    msg = ams_gen.SampMengNewOrderReqMsg(ioc=ioc, qty=qty, price=ams_gen.I64Price8(price),
                                         symbol=ams_gen.SampMengSymbol(algo_gen.RnullStr8(symbol.encode())), user=user)
    buf = bytearray(msg.size())
    msg.encode_into(buf)
    return bytes(buf)


ORDERS = [order(100, 1250000000, 'ACME', 7), order(-40, 1275000000, 'ACME', 9),
          order(5, 10125000000, 'INIT', 7, ioc=True)]


class App:
    """The example's state.  The layout store and the schema loader take their
    events first, and hand on the rest."""

    def __init__(self, stream):
        self.stream = stream
        self.admin = x2.Admin()
        self.layout = x2.LayoutStore(ams_gen.SampMengNewOrderReqMsg.OPENACR)
        self.schema = x2.Schema()
        self.create = self.index = self.open = self.fetch = None
        self.indexed = False
        self.sid = None
        self.eof = 0

    def handle(self, c, e):
        for e1 in self.layout.handle(c, e):
            for e2 in self.schema.handle(c, e1):
                self.take(c, e2)

    def take(self, c, e):
        for end in self.admin.handle(e):
            self.ended(c, end)
        if isinstance(e, x2.AuthOk) and self.create is None:
            self.create = c.rid()
            self.admin.create_stream(c, self.create, self.stream)
        elif isinstance(e, x2.Appmsg):
            if not e.cluster_type:
                raise x2.Refused('the cluster gave the layout no type number: %s' % e.error)
            print('layout %s type %d is cluster type %d' % (lib_x2prot.schema_id_text(e.sid), e.local_type,
                                                           e.cluster_type), flush=True)
            # a keyed index is declared on a stream that holds no record yet, so
            # the orders wait for the declaration to end
            self.index = c.rid()
            self.admin.create_index(c, self.index, self.stream + ':byuser', lib_x2prot.schema_id_text(e.sid) + '/user')
        elif isinstance(e, x2.Opened) and e.rid == self.open and e.write and self.sid is None:
            self.sid = e.sid
            self.eof = e.eof
            self.publish(c)
        elif isinstance(e, x2.SyncEnd) and e.why == x2_gen.UASyncEndMsg_why_answered and self.fetch is None:
            self.fetch = c.rid()
            c.fetch(self.fetch, self.sid, self.eof, self.eof + len(ORDERS), x2.fetch_flags(acklevel=1))
        elif isinstance(e, x2.Records):
            for rec in e.messages(self.sid):
                user = self.schema.field(c, rec.payload, 'user', lib_x2cli_gen.Fieldkind_int_)
                qty = self.schema.field(c, rec.payload, 'qty', lib_x2cli_gen.Fieldkind_int_)
                sym = self.schema.field(c, rec.payload, 'symbol', lib_x2cli_gen.Fieldkind_string)
                # the record reaches the app under its own number, and the
                # cluster keeps it under the layout's
                print('order type %d cluster type %d user %d qty %d symbol %s' % (
                    struct.unpack_from('<I', rec.payload)[0], c.appmsg_cluster_type(rec.payload),
                    user.i, qty.i, sym.str), flush=True)
        elif isinstance(e, x2.FetchEnd):
            c.leave()
        elif isinstance(e, x2.GwError):
            raise x2.Refused('the gateway refused: %s' % e.text)

    def ended(self, c, end):
        """A command ended: the create opens the stream for append, and the
        index declaration lets the orders go."""
        if end.err is not None:
            raise end.err
        if end.request_id == self.create:
            self.open = c.rid()
            c.open(self.open, self.stream, 'append')
        elif end.request_id == self.index:
            self.indexed = True
            self.publish(c)

    def publish(self, c):
        """Publish the orders once the stream is open and the index is declared,
        and sync.  Each order goes out under its own type number, 2004, and the
        client sends it under the cluster's."""
        if self.sid is None or not self.indexed:
            return
        ref = c.publish(self.sid, self.eof, ORDERS)
        if ref is not None:
            raise x2.Refused('the publish was refused, why %d' % ref.why)
        c.sync(self.sid)


def main():
    """Parse the command line, run the example, and return the exit code."""
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('-gw', '--gw', required=True, help='gateway x2 port, host:port or :port on this host')
    parser.add_argument('-stream', '--stream', default='/public/orders', help='the stream of orders')
    parser.add_argument('-token', '--token', default=None, help='the bearer token')
    args = parser.parse_args()
    try:
        x2.run(x2.Options(args.gw, token=args.token), App(args.stream).handle)
    except x2.X2Error as e:
        print('appmsg: %s' % e, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
