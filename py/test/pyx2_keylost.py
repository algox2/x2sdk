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
# Source: py/test/pyx2_keylost.py
#

"""Read key addresses with pyx2 against the scripted gateway of py/test/fakegw.py,
and print what the gateway read and what each read took.  The comptest pyx2.KeyLost
runs it in a process of its own, since a process holds one Connector.

1. s[a]@.. follows the key: the gateway takes a UGFollowKeyMsg, answers one record,
   and drops the connection.  On the next connection the library opens the stream
   again and asks the follow again, and the second record arrives.
   No frame but the abort follows the second follow, so the library asked it once.
2. s[c], a plain key: a UGQueryKeyMsg asks it, and its miss ends the read with no
   record.
3. s[d]@<time>.. asks a UGQueryIndexTimeMsg with its start and an open end.
4. s[e]: the gateway drops the connection under its UGQueryKeyMsg, and the next
   connection asks it again and answers it.

Usage: pyx2_keylost.py, with the directory holding pyx2.so on PYTHONPATH."""

import os
import struct
import sys
import threading

import pyx2

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fakegw  # noqa: E402
from gen import x2_gen  # noqa: E402

STREAM = b'/public/kl'


def encode(msg):
    buf = bytearray(msg.size())
    msg.encode_into(buf)
    return bytes(buf)


def keys_of(packed):
    """The keys of PACKED, x2.Key records back to back."""
    out = []
    off = 0
    while off < len(packed):
        _, length = struct.unpack_from('<II', packed, off)
        out.append(bytes(x2_gen.Key.decode(packed[off:off + length]).key).decode())
        off += length
    return out


def answer(conn, request_id, *recs):
    """Answer the query REQUEST_ID with one GUQueryRecMsg per record of RECS."""
    conn.send(*[x2_gen.GUQueryRecMsg(request_id=request_id, rec=rec) for rec in recs])


def record(pos, data):
    return encode(fakegw.txn(fakegw.read_id(), pos, [data]))


def miss(key):
    flags = x2_gen.KeyedFlags(1)  # del
    return encode(x2_gen.KeyedMsg(flags=flags, key=key))


def frames_until(conn, cls):
    """The names of the frames the client sends up to and including one of type CLS,
    and that frame, decoded."""
    names = []
    while True:
        typ, frame = conn.recv()
        name = {x2_gen.UGFollowKeyMsg.TYPE: 'UGFollowKeyMsg', x2_gen.UGQueryKeyMsg.TYPE: 'UGQueryKeyMsg',
                x2_gen.UGEndRequestMsg.TYPE: 'UGEndRequestMsg'}.get(typ)
        if name:
            names.append(name)
        if typ == cls.TYPE:
            return names, cls.decode(frame)


def serve(gw, lines, go):
    """Script the three connections; LINES receives what the gateway read."""
    conn = gw.accept()
    conn.login()
    conn.answer_open(fakegw.read_id(), 10, name=STREAM)
    follow = conn.expect(x2_gen.UGFollowKeyMsg)
    lines.append('follow key:%s prefix:%s' % (bytes(follow.key).decode(), follow.prefix))
    answer(conn, follow.request_id, record(3, b'a:1'))
    go.wait(5)
    conn.close()
    lines.append('connection dropped')
    conn = gw.accept()
    conn.login()
    conn.answer_open(fakegw.read_id(), 10, name=STREAM)
    lines.append('stream opened again')
    follow = conn.expect(x2_gen.UGFollowKeyMsg)
    lines.append('follow asked again key:%s' % bytes(follow.key).decode())
    answer(conn, follow.request_id, record(7, b'a:2'))
    names, abort = frames_until(conn, x2_gen.UGEndRequestMsg)
    lines.append('then %s, the follow aborted: %s' % (' '.join(names), abort.request_id.value == follow.request_id.value))
    conn.send(x2_gen.GUEndRequestMsg(request_id=abort.request_id, retcode=1))
    conn.answer_open(fakegw.read_id(), 10, name=STREAM)
    query = conn.expect(x2_gen.UGQueryKeyMsg)
    lines.append('key query keys:%s' % ','.join(keys_of(bytes(query.key))))
    answer(conn, query.request_id, miss(b'c'))
    conn.send(x2_gen.GUEndRequestMsg(request_id=query.request_id))
    conn.answer_open(fakegw.read_id(), 10, name=STREAM)
    window = conn.expect(x2_gen.UGQueryIndexTimeMsg)
    lines.append('time window key:%s from:%d open_end:%s' % (bytes(window.key).decode(), window.tbeg.value, window.tend.value == 0))
    conn.send(x2_gen.GUEndRequestMsg(request_id=window.request_id))
    conn.answer_open(fakegw.read_id(), 10, name=STREAM)
    query = conn.expect(x2_gen.UGQueryKeyMsg)
    lines.append('key query keys:%s' % ','.join(keys_of(bytes(query.key))))
    conn.close()
    lines.append('connection dropped')
    conn = gw.accept()
    conn.login()
    conn.answer_open(fakegw.read_id(), 10, name=STREAM)
    query = conn.expect(x2_gen.UGQueryKeyMsg)
    lines.append('key query asked again keys:%s' % ','.join(keys_of(bytes(query.key))))
    answer(conn, query.request_id, record(9, b'e:1'))
    conn.send(x2_gen.GUEndRequestMsg(request_id=query.request_id))
    go.wait(5)
    conn.close()


def take(r, n):
    """The text of the first N records read R takes."""
    out = []
    while len(out) < n:
        batch = r.next_batch(10)
        if batch is None:
            break
        out += [rec.text() for rec in batch]
    return out


def main():
    gw = fakegw.Gateway()
    lines = []
    go = threading.Event()
    t = threading.Thread(target=serve, args=(gw, lines, go), daemon=True)
    t.start()
    c = pyx2.Connector(gw=gw.addr, backoff=0.5)
    c.wait_connected(10)
    r = c.read('/public/kl[a]@..')
    got = take(r, 1)
    go.set()
    got += take(r, 1)
    print('follow took', got)
    r.close()
    go.clear()
    r = c.read('/public/kl[c]')
    print('key took', take(r, 10), 'done', r.done)
    r.close()
    r = c.read('/public/kl[d]@2025-11-05T18:00:00Z..')
    print('window took', take(r, 10), 'done', r.done)
    r.close()
    r = c.read('/public/kl[e]')
    print('lost key took', take(r, 10), 'done', r.done)
    r.close()
    go.set()
    t.join(10)
    for line in lines:
        print('gateway:', line)
    c.close()
    gw.close()


main()
