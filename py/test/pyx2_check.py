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
# Source: py/test/pyx2_check.py
#

"""Drive pyx2, the Python module that is lib_x2cli, against one gateway, and
print what each call answers.  The comptest pyx2.Smoke runs it against a fresh
instance where x2write has put two records on /public/anon, and holds the output
to its golden.

Usage: pyx2_check.py <gw> [<token>], the gateway as Connector(gw=...) takes it
and the token of the login, anon when none is given, with the directory holding
pyx2.so on PYTHONPATH."""

import os
import sys
import threading

import pyx2

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from gen import x2_gen  # noqa: E402


def show_error(what, call):
    """Print the exception CALL raises, labelled WHAT, or that it raised none."""
    try:
        call()
        print('%s: no error' % what)
    except pyx2.Timeout as e:
        print('%s: Timeout: %s' % (what, e))
    except pyx2.Error as e:
        print('%s: Error: %s' % (what, e))
    except RuntimeError as e:
        print('%s: RuntimeError: %s' % (what, e))
    except TypeError as e:
        print('%s: TypeError: %s' % (what, e))
    except ValueError as e:
        print('%s: ValueError: %s' % (what, e))


def main():
    token = sys.argv[2] if len(sys.argv) > 2 else ''
    c = pyx2.Connector(gw=sys.argv[1], token=token)
    print('connected', c.wait_connected(30))
    show_error('second connector', lambda: pyx2.Connector(gw=sys.argv[1], token=token))

    # a bounded read ends at the eof the open saw
    r = c.read('/public/anon@0..eof')
    for rec in r:
        print('read', rec.stream, rec.seq, rec.data, rec.seq_time > 0)
    print('done', r.done, r.streams)

    # a follow from the eof sees what is published after the open, and publish
    # takes bytes, str and any other bytes-like object
    f = c.read('/public/anon@eof..')
    w = c.write('/public/anon')
    w.publish(b'FESTINA LENTE')
    w.publish('ALEA IACTA EST')
    w.publish(bytearray(b'CARPE DIEM'))
    w.publish(memoryview(b'MEMENTO MORI'))
    print('flush eof', w.flush(30), 'next seq', w.seq)
    got = []
    while len(got) < 4:
        got.extend(f.next_batch(30).data())
    print('follow', got)
    show_error('quiet follow', lambda: f.next_batch(0.2))

    # a JSON record and a keyed record carry fields that Rec.field reads, and a
    # framed message publishes as it is
    raw = x2_gen.RawMsg(data=b'PANTA RHEI')
    frame = bytearray(raw.size())
    raw.encode_into(frame)
    w.publish_json('{"sym": "X2", "px": 101.5, "qty": 3, "ok": true, "book": {"bid": [7, 8]}}')
    w.publish_keyed('k1', b'v1')
    w.publish_msg(bytes(frame))
    w.flush(30)
    got = []
    while len(got) < 3:
        got.extend(f.next_batch(30))
    json, keyed, framed = got
    print('framed', framed.data, framed.type == x2_gen.RawMsg.TYPE)
    print('json', [json.field(p) for p in ('sym', 'px', 'qty', 'ok', 'book.bid.1', 'none')])
    print('keyed', keyed.field('@key'), keyed.field(''), keyed.type)

    # one read of a stream at a time, on one connector
    show_error('second read', lambda: list(c.read('/public/anon@0..eof')))
    f.close()
    print('after close', [b.data for b in c.read('/public/anon@0..eof')])

    # a range read its program extends a step at a time, as a paced reader does
    e = c.read('/public/anon@0..0')
    e.wait_open(30)
    got = []
    for end in (2, 4):
        e.extend(end)
        while len(got) < end:
            got.extend(e.next_batch(30).data())
    print('extend', len(got), got[3], e.done)
    e.close()

    show_error('no stream', lambda: list(c.read('/no/such/stream@0..eof')))
    show_error('bad range', lambda: c.read('/public/anon@x..y'))
    show_error('bad mode', lambda: c.write('/public/anon', mode='read'))
    show_error('framed message', lambda: w.publish_msg(b'short'))
    # a list of ints exports no buffer, so publish refuses it
    show_error('list of ints', lambda: w.publish([65, 66]))

    t = threading.Thread(target=lambda: show_error('other thread', lambda: c.read('/public/anon')))
    t.start()
    t.join()

    w.close()
    show_error('closed writer', lambda: w.publish(b'x'))

    # an acked writer counts the gateway's answer to each publish
    a = c.write('/public/anon', ack=True)
    for i in range(3):
        a.publish('ACK %d' % i)
    for _ in range(300):
        if a.npending == 0:
            break
        c.poll(0.1)
    print('acked', a.nack, a.npending, a.nlost)
    a.close()
    show_error('acked append', lambda: c.write('/public/anon', mode='append', ack=True))

    # cluster commands: a create of a name that exists succeeds, and a refused
    # command raises with the cluster's status and reason
    show_error('create dir', lambda: c.create_dir('/public/pyx2', 30))
    show_error('create stream', lambda: c.create_stream('/public/pyx2/fills', 30))
    show_error('create again', lambda: c.create_stream('/public/pyx2/fills', 30))
    show_error('create part', lambda: c.create_part('/public/pyx2/orders', 2, 30))
    show_error('acl add', lambda: c.acl_add('/public/pyx2/fills', 'alice', '+r', 30))
    show_error('acl add bob', lambda: c.acl_add('/public/pyx2/fills', 'bob', '+rw', 30))
    show_error('acl del bob', lambda: c.acl_del('/public/pyx2/fills', 'bob', 30))
    show_error('create in sys', lambda: c.create_stream('/sys/pyx2', 30))
    show_error('npart -1', lambda: c.create_part('/public/pyx2/orders', -1, 30))
    # a newline reaches the gateway escaped, inside the one path it names, which path -create refuses
    show_error('newline in path', lambda: c.create_stream('/public/pyx2/a\nb', 30))
    c.close()
    show_error('closed connector', lambda: c.read('/public/anon@0..eof'))


main()
