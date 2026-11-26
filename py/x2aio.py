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
# Source: py/x2aio.py
#

"""Drive the pure-Python client on asyncio, x2.aio.run, against a gateway, and
print one line per check: x2aio.check  name:<check>  result:ok, or result:fail
with what went wrong.  It uses the client's public API alone, as an app would,
and exits 1 when a check fails.

The checks run as one asyncio task beside the loop.  The task makes each
request on the loop through an x2.queue, and reads the events, which the
handler puts on an asyncio queue in the order the loop delivered them.  The
task cuts the connection by shutting down the socket that the loop dialed
through the dialer option, and the loop takes that as a lost connection.

The checks: open a stream and publish records and sync to their eof; fetch them
back exactly; reopen a writer after a cut and its eof; a pubcredit refusal and
PubRoom; cut the connection mid-fetch and see each message once; abort a tail
fetch; a partition fetch with the carrier fields (the token must be root's); a
publish with an ack; Unreachable against two dead ports."""

import argparse
import asyncio
import socket
import sys

from gen import x2_gen

import x2

N = 2000
WAIT = 20.0


class Fail(Exception):
    """A check failed; the text says how."""


class Script:
    """One run of the loop as the checks see it: its events in order, a way to
    make requests on it, and the socket of its connection, SOCK, which the loop
    dials through OPTS's dialer."""

    def __init__(self, opts):
        self.events = asyncio.Queue()
        self.q = x2.queue(lambda c, fn: fn(c))
        self.sock = None
        opts.dialer = self.dial
        self.task = asyncio.ensure_future(x2.aio.run(opts, self.handle, [self.q]))

    def handle(self, c, e):
        self.events.put_nowait(e)

    def dial(self, addr):
        """Dial ADDR as the loop does, and keep the socket for cut."""
        self.sock = x2.dial_tcp(addr)
        return self.sock

    def cut(self):
        """Shut the connection's socket down under the loop, which reads its
        end as a lost connection: the x2cli library dials again and reopens
        what it holds."""
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass

    async def call(self, fn):
        """What FN(client) returns, run on the loop."""
        fut = asyncio.get_running_loop().create_future()

        def run(c):
            try:
                fut.set_result(fn(c))
            except Exception as err:
                fut.set_exception(err)
        self.q.put(run)
        return await asyncio.wait_for(fut, WAIT)

    async def until(self, pred, what, timeout=WAIT):
        """The first value PRED returns that is not None, taking events in
        order, or Fail naming WHAT once TIMEOUT seconds pass."""
        loop = asyncio.get_running_loop()
        deadline = loop.time() + timeout
        while True:
            try:
                e = await asyncio.wait_for(self.events.get(), max(0.0, deadline - loop.time()))
            except asyncio.TimeoutError:
                raise Fail('no %s in time' % what)
            if isinstance(e, x2.Ended):
                raise Fail('the client ended, reason %d, waiting for %s' % (e.reason, what))
            r = pred(e)
            if r is not None:
                return r

    async def opened(self, rid, what):
        """The Opened of open RID."""
        return await self.until(lambda e: e if isinstance(e, x2.Opened) and e.rid == rid else
                                _refusal(e, rid), what)

    async def open(self, name, mode, what):
        """Open NAME in MODE, and return its request id and its Opened."""
        rid = await self.call(lambda c: c.rid())
        await self.request(lambda c: c.open(rid, name, mode))
        return rid, await self.opened(rid, what)

    async def request(self, fn):
        """Make the request FN(client), and fail on its refusal."""
        ref = await self.call(fn)
        if ref is not None:
            raise Fail('refused: %s, seq %d' % (x2_gen.Refusal_why_Print(ref.why), ref.seq))

    async def leave(self):
        """Leave, and wait for the run to end."""
        if not self.task.done():
            try:
                await self.call(lambda c: c.leave())
            except (RuntimeError, asyncio.TimeoutError):
                pass
        try:
            await asyncio.wait_for(self.task, WAIT)
        except x2.X2Error:
            pass


def _refusal(e, rid):
    """Raise for an event that refuses request RID."""
    if isinstance(e, x2.GwError) and e.rid == rid:
        raise Fail('refused: %r' % e)
    return None


async def publish_all(s, sid, seq, recs):
    """Publish RECS on SID from SEQ, waiting for PubRoom after each pubcredit
    refusal and publishing again from the record it names.  Returns the number
    of refusals."""
    stalls = 0
    i = 0
    while i < len(recs):
        rest = recs[i:]
        at = seq + i
        ref = await s.call(lambda c: c.publish(sid, at, rest))
        if ref is None:
            break
        if ref.why != x2_gen.Refusal_why_no_room:
            raise Fail('publish refused: %s' % x2_gen.Refusal_why_Print(ref.why))
        stalls += 1
        await s.until(lambda e: True if isinstance(e, x2.PubRoom) and e.sid == sid else None,
                      'PubRoom')
        i = ref.seq - seq
    return stalls


async def fetch_all(s, sid, beg, end):
    """The messages of [BEG, END) of SID, fetched in one fetch."""
    rid = await s.call(lambda c: c.rid())
    await s.request(lambda c: c.fetch(rid, sid, beg, end))
    got = []
    while True:
        e = await s.until(lambda e: e if (isinstance(e, (x2.Records, x2.FetchEnd)) and e.rid == rid)
                          else _refusal(e, rid), 'records')
        if isinstance(e, x2.FetchEnd):
            if e.retcode != 0:
                raise Fail('the fetch ended early: %d %s' % (e.retcode, e.text))
            return got
        got.extend(e.messages(sid))


async def check(name, fn):
    """Run check FN and print its line; True when it passed."""
    try:
        await fn()
        print('x2aio.check  name:%s  result:ok' % name)
        return True
    except (Fail, x2.X2Error) as e:
        print('x2aio.check  name:%s  result:fail  why:"%s"' % (name, e))
        return False
    finally:
        sys.stdout.flush()


def dead_ports(n):
    """N local ports that nothing listens on."""
    out = []
    for _ in range(n):
        sock = socket.socket()
        sock.bind(('127.0.0.1', 0))
        out.append('127.0.0.1:%d' % sock.getsockname()[1])
        sock.close()
    return out


async def run(args):
    """Run every check against the gateway ARGS names, and return the exit
    code."""
    st = {}
    recs = [x2.raw(b'x2aio-%d' % i) for i in range(N)]
    ok = True
    s = Script(x2.Options(args.gw, token=args.token, hb=True))
    await s.until(lambda e: e if isinstance(e, x2.AuthOk) else None, 'AuthOk')

    async def open_publish_sync():
        w, o = await s.open(args.stream, 'lane', 'Opened of the writer')
        st['w'], st['sid'], st['base'] = w, o.sid, o.eof
        await publish_all(s, o.sid, o.eof, recs)
        await s.request(lambda c: c.sync(o.sid))
        y = await s.until(lambda e: e if isinstance(e, x2.SyncEnd) and e.sid == o.sid else None,
                          'SyncEnd')
        if y.eof != o.eof + N:
            raise Fail('synced eof %d, want %d' % (y.eof - o.eof, N))
    ok &= await check('open_publish_sync', open_publish_sync)

    async def read_open():
        _, o = await s.open(args.stream, 'read', 'Opened of the reader')
        st['rsid'] = o.sid
    ok &= await check('open_read', read_open)

    async def fetch_back():
        got = await fetch_all(s, st['rsid'], st['base'], st['base'] + N)
        if [m.payload for m in got] != recs:
            raise Fail('fetched %d messages, not the %d published' % (len(got), N))
    ok &= await check('fetch_back', fetch_back)

    async def reopen():
        s.cut()
        await s.until(lambda e: True if isinstance(e, x2.Disconnected) else None, 'Disconnected')
        o = await s.opened(st['w'], 'Opened of the reopen')
        if o.eof != st['base'] + N:
            raise Fail('reopen eof %d, want %d' % (o.eof - st['base'], N))
    ok &= await check('reopen_eof', reopen)

    async def pubcredit():
        big = [x2.raw(b'x' * 1000)] * 4000
        seq = st['base'] + N
        stalls = 0
        for _ in range(10):
            stalls += await publish_all(s, st['sid'], seq, big)
            seq += len(big)
            if stalls:
                break
        if not stalls:
            raise Fail('the cluster granted no pubcredit, or never ran it out')
        st['eof'] = seq
    ok &= await check('pubcredit_refused_then_pubroom', pubcredit)

    async def fetch_cut():
        # the fetch's range ends TAIL records past the eof, and those are
        # published only after the cut's Disconnected, so the fetch is still
        # open when the cut lands, however fast the range before it arrived
        tail = [x2.raw(b'x2aio-tail-%d' % i) for i in range(16)]
        beg, end = st['base'] + N, st['eof'] + len(tail)
        rid = await s.call(lambda c: c.rid())
        await s.request(lambda c: c.fetch(rid, st['rsid'], beg, end))
        got = []
        cut = False
        lost = False
        # the writer's reopen and the resumed fetch answer in either order, so one wait takes
        # both, and the tail goes out on the writer's Opened
        while True:
            e = await s.until(lambda e: e if ((isinstance(e, (x2.Records, x2.FetchEnd)) and e.rid == rid)
                                              or (isinstance(e, x2.Opened) and e.rid == st['w'])
                                              or isinstance(e, x2.Disconnected))
                              else _refusal(e, rid) or _refusal(e, st['w']), 'records')
            if isinstance(e, x2.Disconnected):
                lost = True
            elif isinstance(e, x2.Opened):
                await publish_all(s, st['sid'], st['eof'], tail)
            elif isinstance(e, x2.FetchEnd):
                if e.retcode != 0:
                    raise Fail('the fetch ended early: %d %s' % (e.retcode, e.text))
                break
            else:
                got.extend(e.messages(st['rsid']))
                if not cut and len(got) >= (st['eof'] - beg) // 4:
                    s.cut()
                    cut = True
        st['eof'] = end
        if not lost:
            raise Fail('the fetch ended with no Disconnected for the cut')
        seqs = [m.seq for m in got]
        if seqs != list(range(beg, end)):
            raise Fail('%d messages, %d distinct, of %d' % (len(seqs), len(set(seqs)), end - beg))
    ok &= await check('fetch_cut_resumes_once', fetch_cut)

    async def tail_abort():
        rid = await s.call(lambda c: c.rid())
        await s.request(lambda c: c.fetch(rid, st['rsid'], st['eof'], x2.TAIL))
        await s.request(lambda c: c.publish(st['sid'], st['eof'], [x2.raw(b'tail')]))
        e = await s.until(lambda e: e if isinstance(e, x2.Records) and e.rid == rid else None,
                          'Records of the tail fetch')
        if [m.data for m in e.messages(st['rsid'])] != [b'tail']:
            raise Fail('the tail fetch read %r' % e.messages(st['rsid']))
        await s.request(lambda c: c.abort(rid, 'done'))
        fe = await s.until(lambda e: e if isinstance(e, x2.FetchEnd) and e.rid == rid else None,
                           'FetchEnd')
        if fe.retcode != 1:
            raise Fail('FetchEnd retcode %d' % fe.retcode)
        st['eof'] += 1
    ok &= await check('tail_fetch_abort', tail_abort)

    async def partition():
        first = (await fetch_all(s, st['rsid'], st['base'], st['base'] + 1))[0]
        want = x2_gen.StreamId()
        want.part = x2_gen.StreamId(first.stream_id).part
        for k in range(16):
            rid = await s.call(lambda c: c.rid())
            await s.request(lambda c: c.open(rid, '/sys/txn/part-%d' % k, 'read'))
            e = await s.until(lambda e: e if (isinstance(e, (x2.Opened, x2.OpenEnd, x2.GwError))
                                              and e.rid == rid) else None, 'partition open')
            if isinstance(e, x2.Opened) and e.sid == want.value:
                got = await fetch_all(s, e.sid, first.part_seq, first.part_seq + 1)
                m = got[0]
                if m.payload != recs[0] or m.seq != first.part_seq:
                    raise Fail('the partition read gave another message')
                missing = [f for f, v in (('seq_time', m.seq_time), ('event_time', m.event_time),
                                          ('stream_id', m.stream_id)) if not v]
                if m.part_seq == x2.TAIL or m.src is None or m.epoch is None:
                    missing.append('part_seq, src or epoch')
                if missing:
                    raise Fail('carrier fields missing: %s' % ', '.join(missing))
                return
        raise Fail('no partition path holds the stream')
    ok &= await check('partition_fetch_carriers', partition)

    async def ack():
        rid = await s.call(lambda c: c.rid())
        await s.request(lambda c: c.publish_ack(rid, st['sid'], [x2.raw(b'ack1'), x2.raw(b'ack2')]))
        a = await s.until(lambda e: e if (isinstance(e, (x2.Acked, x2.Rejected, x2.GwError))
                                          and e.rid == rid) else None, 'Acked')
        if not isinstance(a, x2.Acked) or a.end - a.beg != 2:
            raise Fail('answer %r' % a)
    ok &= await check('publish_ack_acked', ack)
    await s.leave()

    async def unreachable():
        u = Script(x2.Options(dead_ports(2), hb=False, conn_backoff=0.05))
        try:
            e = await u.until(lambda e: e if isinstance(e, (x2.Unreachable, x2.AuthOk)) else None,
                              'Unreachable')
            if not isinstance(e, x2.Unreachable) or e.why != x2_gen.UAUnreachableMsg_why_dial \
                    or not e.error:
                raise Fail('got %r' % e)
        finally:
            await u.leave()
    ok &= await check('unreachable_two_dead_ports', unreachable)
    return 0 if ok else 1


def main():
    """Run every check against the gateway the command line names."""
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('-gw', '--gw', required=True, help='gateway x2 port, host:port')
    p.add_argument('-stream', '--stream', default='/public/anon', help='stream to write and read')
    p.add_argument('-token', '--token', default=None, help="root's bearer token")
    return asyncio.run(run(p.parse_args()))


if __name__ == '__main__':
    sys.exit(main())
