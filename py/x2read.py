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
# Source: py/x2read.py
#

"""The Python x2read: it takes the C++ x2read's command line and does what that
x2read does with it, so a test may run either.  It reads one or more streams,
each over a range of its own, or the keys of a key address, and prints one line
per message: the data of an x2.RawMsg, key:data of an x2.KeyedMsg that carries
one, and the raw bytes of any other payload.  It carries the options below and
refuses any other.

    x2read.py [-gw:<gateways>] <stream>[@<range>]|<keyaddr>... [-format:human|none] [-report] [-progress:SEC] [-q]
              [-conn_max_retry:N] [-conn_backoff:SEC] [-conn_timeout:SEC] [-token:TOKEN] [-user:USER] [-r] [-env:ENV]
              [-schema:none|lazy] [-field:PATH] [-watch:0]

A stream is an address, which lib_x2prot splits and whose range it parses, as
the C++ x2read does.  A range takes every form of a position range that the
x2read README defines, eof-relative ones included, and a bare stream name reads
as `..`.  Each range resolves against the eof that its own open answers.  A key
address takes every form the x2read README defines but the follow, name[key],
name[prefix%], name[a]..[b], name[], name:index[...] and
name[key]@<histrange>, and reads it with x2.KeyRead.  The tool refuses an
address whose key part is malformed, and a key follow (name[key]@..), which the
C++ x2read reads.  The lines of several streams interleave as their records
arrive, and no line names its stream, as in the C++ x2read.  The run ends once
every read has reached the end of its range, so a read that follows the tail
keeps it going.  -format:none prints no message and turns on -q, as in the C++
x2read.  -field prints the field at PATH of each
message in place of the message, as a lib_x2cli.Fieldval row.  -schema:lazy
loads the layout of each app message the read meets from /sys/schema, and
holds its record back until the layout arrives, so a field of an app message
reads by its layout (x2.Schema).  A field of a JSON or Avro body reads as
unparsed.

The tool prints the C++ x2read's report.x2read line with the same fields in the
same order.  It counts the messages read (tot_msgs) and their bytes, headers
included (tot_bytes), over every stream, and its stream field joins the streams
as the command line names them with commas.  -progress prints the line as the
loop starts and every SEC seconds after, with the rates since the last line.
-report or -progress prints it once more when the run ends, however it ends,
with the rates over the whole run.  SIGTERM and SIGUSR1 end the run, as they end
the C++ x2read, so a caller that bounds a read with timeout reads its count from
that line.  Its connection prints the C++ x2read's connect lines on stderr
(x2tool).  It runs on the loop (x2.run), and its handler stands for the hooks of
the C++ x2read (cpp/x2read/x2read.cpp)."""

import signal
import sys
import threading
import time

from gen import x2_gen

import lib_x2prot
import x2
import x2tool
from x2.events import msg_type
from algo_lib import double, keyval, ssim_val, untime


def line(rec):
    """The line printed for message REC: the data of an x2.RawMsg, KEY:DATA of
    an x2.KeyedMsg that carries an x2.RawMsg, as the C++ x2read prints both, and
    the payload whole for any other message.  A message shorter than its type
    says, which a writer of the stream can publish, prints whole, so the read
    goes on."""
    ret = rec.data
    try:
        if msg_type(rec.payload) == x2_gen.KeyedMsg.TYPE:
            keyed = x2_gen.KeyedMsg.decode(rec.payload)
            inner = bytes(keyed.payload)
            if msg_type(inner) == x2_gen.RawMsg.TYPE:
                ret = bytes(keyed.key) + b':' + bytes(x2_gen.RawMsg.decode(inner).data)
    except ValueError:
        ret = rec.data
    return ret


def record_sid(rec):
    """The stream id of message REC with the lane taken off, as a key read
    names its streams."""
    sid = x2_gen.StreamId(rec.stream_id)
    sid.lane = x2_gen.StreamId().lane
    return sid.value


def record_line(rec, path):
    """The report.x2read_record line the C++ x2read prints for message REC of a
    row read (PrintRecord): its position, its stream with the lane taken off,
    PATH, the path the read opened that stream by, and its line (line), trimmed
    on the right and quoted, so the bytes a writer chose never start a line of
    their own."""
    return ('report.x2read_record' + keyval('seq', rec.seq)
            + keyval('stream_id', x2tool.stream_id_text(record_sid(rec)))
            + keyval('path', path)
            + '  data:' + ssim_val(line(rec).rstrip())).encode()


class Spec:
    """One stream the command line names: TEXT, its range included, NAME the
    stream and RNG the range, an x2_gen.Msgrange.  OPEN_RID is the request id of
    its open once the open went out, OPENED says an answer came, ENDED that the
    open ended, and OPEN_ERR holds the gateway's refusal of the open."""

    def __init__(self, text, name, rng):
        self.text = text
        self.name = name
        self.rng = rng
        self.open_rid = None
        self.opened = False
        self.ended = False
        self.open_err = None


class Fetch:
    """The read of one stream that an open answered, as the C++ x2read keeps it
    in an FFetch: NAME the stream as the command line names it, SID its id,
    NEXT the position past the last message printed, END the end of its range,
    LIVE that the range reaches past the eof at the open, so each message prints
    as it comes, RID the request id of its fetch once the fetch went out, and
    DONE that the range is read."""

    def __init__(self, name, sid, beg, end, live):
        self.name = name
        self.sid = sid
        self.next = beg
        self.end = end
        self.live = live
        self.rid = None
        self.done = False


class Read:
    """The read, as the C++ x2read's hooks take it.  It opens every stream at
    the first login, fetches the ranges an open's answers resolved once that
    open ends, prints each message the fetches deliver, and leaves once every
    range is read.

    SPECS are the streams the command line names (Spec), FMT the -format, LOG
    the ConnLog and OUT the binary file the read prints to.  GW names the
    gateways the loop dials, as the report does.  FETCHES are the reads the
    opens answered (Fetch), and NMSG and NBYTE count what was read over all of
    them.  OVER says the run is over.  ID is the proc id of the client's request
    ids, as the report names it, START the time the run started and LAST what
    the last report counted: (time, nmsg, nbyte), the time in seconds."""

    def __init__(self, specs, fmt, log, out, gw='', keyaddrs=(), texts=None, field=''):
        self.specs = specs
        self.field = field
        self.schema = x2.Schema()
        self.client = None
        self.texts = [sp.text for sp in specs] if texts is None else texts
        self.keyreads = []
        for a in keyaddrs:
            k = x2.KeyRead(a, None, self.key_end)
            k.on_rec = self.key_rec_of(a, k)
            self.keyreads.append(k)
        self.fmt = fmt
        self.log = log
        self.out = out
        self.gw = gw
        self.fetches = []
        self.asked = False
        self.over = False
        self.nmsg = 0
        self.nbyte = 0
        self.id = ''
        self.start = time.monotonic()
        self.last = (self.start, 0, 0)

    def take_id(self, c):
        """Take the proc id of the requests of the client C, which the report
        names, once."""
        if not self.id:
            self.id = x2tool.proc_id_text(c.request_id(0).proc_id.value)

    def progress_report(self):
        """Print the report.x2read line and flush OUT, as the C++ x2read's
        ProgressReport prints it: the messages read and their bytes, their rates
        since the last report, the seconds since the run started, the time, the
        logins, and the connections lost.  The line names the read as the C++
        line does: by the proc id of its requests, its streams as the command
        line names them, joined by commas, and the gateways the loop dials."""
        now = time.monotonic()
        dt = max(1e-10, now - self.last[0])
        line = ('report.x2read' + keyval('id', self.id)
                + keyval('stream', ','.join(self.texts))
                + keyval('gw', self.gw)
                + keyval('msg_sec', double((self.nmsg - self.last[1]) / dt))
                + keyval('mb_sec', double((self.nbyte - self.last[2]) / dt / 1e6))
                + keyval('tot_bytes', self.nbyte) + keyval('tot_msgs', self.nmsg)
                + keyval('elapsed', double(now - self.start))
                + keyval('time', untime(time.time_ns()))
                + keyval('n_connect', self.log.logins) + keyval('n_disconnect', self.log.drops))
        self.out.write(line.encode() + b'\n')
        self.out.flush()
        self.last = (now, self.nmsg, self.nbyte)

    def final_report(self):
        """Print the report that ends the run, as the C++ x2read prints it once
        its main loop ends: its rates run over the whole run."""
        self.last = (self.start, 0, 0)
        self.progress_report()

    def open_of(self, rid):
        """The stream whose open has request id RID and has not ended, or
        None."""
        return next((sp for sp in self.specs if sp.open_rid == rid and not sp.ended), None)

    def fetch_of(self, rid):
        """The read whose fetch has request id RID, or None."""
        return next((f for f in self.fetches if f.rid == rid), None)

    def handle(self, c, e):
        """Take event E (the C++ x2read's h_auth_ok and h_msg)."""
        self.take_id(c)
        self.client = c
        if self.over:
            pass
        elif isinstance(e, x2.AuthOk) and not self.asked:
            self.auth_ok(c)
        elif any(k.handle(c, e) for k in self.keyreads):
            pass
        elif isinstance(e, x2.Opened) and self.open_of(e.rid) is not None:
            self.opened(self.open_of(e.rid), e)
        elif isinstance(e, x2.OpenEnd) and self.open_of(e.rid) is not None:
            self.open_end(c, self.open_of(e.rid))
        elif isinstance(e, x2.Records) and self.fetch_of(e.rid) is not None:
            self.records(c, self.fetch_of(e.rid), e)
        elif isinstance(e, x2.Gap) and self.fetch_of(e.rid) is not None:
            # retention freed [beg, end); the x2cli library moved the fetch past it
            f = self.fetch_of(e.rid)
            if e.beg <= f.next < e.end:
                f.next = e.end
                self.done_maybe(c, f)
        elif isinstance(e, x2.FetchEnd) and self.fetch_of(e.rid) is not None:
            if e.retcode != 0:
                raise x2.Refused('the read of %s ended early: %s'
                                 % (self.fetch_of(e.rid).name, e.text or 'the stream went'))
            self.fetch_of(e.rid).done = True
            self.done_maybe(c)
        elif isinstance(e, x2.GwError):
            self.gw_error(e)
        elif isinstance(e, x2.Closed) and any(f.sid == e.sid for f in self.fetches) \
                and e.reason == x2_gen.Closereason_preempted:
            raise x2.Refused('stream closed by the gateway, reason %d' % e.reason, event=e)

    def refused(self, ref):
        """Raise the refusal REF of a request, when the x2cli library refused
        it."""
        if ref is not None:
            raise x2.Refused('the client refused the request: %s'
                             % x2_gen.Refusal_why_Print(ref.why))

    def auth_ok(self, c):
        """The first login (AuthOkCb, SendOpenStream): open every stream, one
        open per stream the command line names.  The x2cli library opens each
        stream again after a lost connection and carries its fetch on from
        where it got to, so the opens go out once."""
        self.asked = True
        for sp in self.specs:
            sp.open_rid = c.rid()
            self.refused(c.open(sp.open_rid, sp.name, 'read'))
        for k in self.keyreads:
            k.start(c)

    def opened(self, sp, e):
        """An answer to the open of stream SP (In_GUOpenStreamResponseMsg,
        OpenAnswer): its range resolves against the eof and the start that the
        answer reports, and the stream it names gets a read.  A range that
        follows ends at TAIL, which the fetch reads as the live tail.  A read
        that the stream already has, of another stream on the command line or of
        the same open sent again after a lost connection, takes the new end
        while its fetch has not gone out."""
        sp.opened = True
        beg, end = lib_x2prot.msgrange_resolve(sp.rng, e.eof, e.beg)
        end = x2.TAIL if sp.rng.follow else end
        f = next((f for f in self.fetches if f.sid == e.sid), None)
        if f is None:
            self.fetches.append(Fetch(sp.name, e.sid, beg, end, end > e.eof))
        elif f.rid is None:
            f.end = end
            f.live = end > e.eof

    def open_end(self, c, sp):
        """The end of the open of stream SP (In_GUEndRequestMsg, IssueHeldWork):
        every read whose fetch has not gone out fetches its range, and a read
        whose range is empty is done.  An open that answered no stream ends the
        run with an error."""
        sp.ended = True
        if not sp.opened:
            raise sp.open_err or x2.Refused('no stream matches %s' % sp.name)
        for f in self.fetches:
            if f.rid is None and not f.done and f.next >= f.end:
                f.done = True
            elif f.rid is None and not f.done:
                f.rid = c.rid()
                self.refused(c.fetch(f.rid, f.sid, f.next, f.end, x2.fetch_flags(acklevel=1)))
        self.done_maybe(c)

    def records(self, c, f, e):
        """Print each message of a record that read F's fetch delivered
        (In_Txnmsg).  A read below the eof prints at its end, and a live one
        flushes each message."""
        for rec in e.messages(f.sid):
            if rec.seq >= f.end:
                break
            f.next = rec.seq + 1
            self.print_rec(rec)
        if f.live:
            self.out.flush()
        self.done_maybe(c, f)

    def print_rec(self, rec, asrow=False, path=''):
        """Count message REC and print its line, as a report.x2read_record line
        (record_line) naming PATH when ASROW says it comes from a row read."""
        self.nmsg += 1
        self.nbyte += len(rec.payload)
        if self.fmt == 'none':
            pass
        elif self.field:
            self.out.write(x2.fieldval_text(self.schema.field(self.client, rec.payload, self.field)).encode())
            self.out.write(b'\n')
        else:
            self.out.write(record_line(rec, path) if asrow else line(rec))
            self.out.write(b'\n')

    def key_rec_of(self, addr, keyread):
        """The handler of each record of KEYREAD, a read of key address ADDR
        (In_GUQueryRecMsg): print it, naming the path its stream was opened by.
        A read of anything but one plain key is a row read, as in the C++
        x2read."""
        asrow = not lib_x2prot.plain_key_q(lib_x2prot.split_key_addr(addr)[3])
        return lambda c, rec: self.print_rec(rec, asrow, keyread.path_of(record_sid(rec)))

    def key_end(self, c, err):
        """A key read ended: the run goes on to the other reads, or ends with
        the gateway's refusal ERR."""
        if err is not None:
            raise err
        self.done_maybe(c)

    def gw_error(self, e):
        """The gateway refused an open, a reopen of a stream, or a fetch."""
        err = x2.Refused('gateway error reason %d: %s' % (e.reason, e.text), event=e)
        sp = next((sp for sp in self.specs if sp.open_rid == e.rid), None)
        if sp is not None and e.sid is not None:
            raise x2.Refused('the stream could not be opened again: %s' % err)
        if sp is not None:
            sp.open_err = sp.open_err or err
        elif self.fetch_of(e.rid) is not None:
            raise err

    def done_maybe(self, c, f=None):
        """Mark read F done once it reached the end of its range, and finish
        once every open has ended and every read is done (AllDoneQ)."""
        if f is not None and f.next >= f.end:
            f.done = True
        if all(sp.ended for sp in self.specs) and all(f.done for f in self.fetches) \
                and all(k.over for k in self.keyreads):
            self.finish(c)

    def finish(self, c):
        """The run is over: leave, once."""
        if not self.over:
            self.over = True
            self.out.flush()
            self.log.leave(c)


def spec_of(text):
    """The Spec of TEXT, a stream address on the command line with no key part,
    as the C++ x2read's SendOpenStream reads it (lib_x2prot.split_key_addr).  A
    range left out, or empty, reads as `..`: from where the open says a reader
    starts, following the tail.  Raise ToolError for an address whose key part
    is malformed, and for a range off the grammar."""
    ok, name, rngtext, _ = lib_x2prot.split_key_addr(text)
    if not ok:
        raise x2tool.ToolError('bad key address %s' % text)
    ok, rng = lib_x2prot.msgrange_parse_str(rngtext or '..')
    if not ok:
        raise x2tool.ToolError('bad range %s' % rngtext)
    return Spec(text, name, rng)


def ticks(q, every, stop):
    """Put an item on the queue Q every EVERY seconds, until STOP is set: the
    clock of the progress reports.  The thread that runs it touches the queue
    alone."""
    while not stop.wait(every):
        q.put(None)


def run(args=None, out=None):
    """Read the command line ARGS, sys.argv's by default, the streams and their
    ranges, and print what it read to OUT, stdout by default.  SIGTERM and
    SIGUSR1 put an item on a queue of the loop, and the run leaves when the
    loop takes it, as the C++ x2read's handler asks its main loop to end; a run
    off the main thread, as in a test, takes no signal.  Under -progress a
    queue of the loop prints the reports, and a thread of its own feeds the
    queue at the interval.  The queue holds one item when the loop starts, so
    the first report prints then, as the C++ x2read's recurring timer first
    runs at once.  The final report prints once the loop returns, as the C++
    x2read prints it after its main loop."""
    cmd = x2tool.parse(sys.argv[1:] if args is None else args,
                       ['gw', 'stream', 'format', 'report', 'progress', 'q', 'conn_max_retry',
                        'conn_backoff', 'conn_timeout', 'token', 'schema', 'field', 'watch', 'user', 'r', 'env'])
    out = sys.stdout.buffer if out is None else out
    # amc writes an enum option even at its default, so these come with every
    # command line a test builds; only their defaults are carried out
    schema = cmd.str('schema', 'none')
    if schema not in ('none', 'lazy'):
        raise x2tool.ToolError('-schema:%s is not supported' % schema)
    if cmd.str('watch', '') not in ('', '0'):
        raise x2tool.ToolError('-watch:%s is not supported' % cmd.str('watch', ''))
    streams = cmd.list('stream') + cmd.pos
    if not streams:
        raise x2tool.ToolError('no stream to read')
    fmt = cmd.str('format', 'human')
    if fmt not in ('human', 'none'):
        raise x2tool.ToolError('-format:%s is not supported' % fmt)
    specs = []
    keyaddrs = []
    for text in streams:
        ok, _, _, keyspec = lib_x2prot.split_key_addr(text)
        if ok and keyspec.keyed:
            keyaddrs.append(text)
        else:
            specs.append(spec_of(text))
    report = cmd.bool('report')
    progress = cmd.float('progress', 0.0)
    opts = x2tool.options(cmd, 'random', 'x2read')
    # the C++ x2read prints no text beside output that is not text
    log = x2tool.ConnLog('x2read', cmd.bool('q') or fmt == 'none')
    # the C++ x2read names the gateways it resolved, as it dials them
    try:
        read = Read(specs, fmt, log, out, gw=opts.gw, keyaddrs=keyaddrs, texts=streams, field=cmd.str('field', ''))
    except ValueError as e:
        raise x2tool.ToolError(str(e))
    stop_q = x2.queue(lambda c, _: read.finish(c))
    inputs = [stop_q]
    saved = {}
    if threading.current_thread() is threading.main_thread():
        for signum in (signal.SIGTERM, signal.SIGUSR1):
            saved[signum] = signal.signal(signum, lambda *_: stop_q.put(None))
    stop = threading.Event()
    if progress > 0:
        def tick(c, _):
            read.take_id(c)
            read.progress_report()
        q = x2.queue(tick)
        q.put(None)
        threading.Thread(target=ticks, args=(q, progress, stop), name='x2read-progress',
                         daemon=True).start()
        inputs.append(q)
    try:
        handler = read.handle
        if schema == 'lazy':
            # the loader takes each event first, and hands on the events to act
            # on, holding a record back until the layouts it needs arrive
            def handler(c, e):
                for e2 in read.schema.handle(c, e):
                    read.handle(c, e2)
        x2tool.run(opts, log, handler, inputs)
    finally:
        for signum, handler in saved.items():
            signal.signal(signum, handler)
        stop.set()
        if report or progress > 0:
            read.final_report()
        out.flush()


if __name__ == '__main__':
    x2tool.main('x2read', run)
