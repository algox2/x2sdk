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
# Source: py/atf_x2cli.py
#

"""The Python client's driver for the conformance comptests.  It runs the loop
(x2.run) against the gateways -gw names, runs one app request per line of stdin,
and prints each event as one line on stdout, in the words and the format of the
C++ atf_x2cli (cpp/atf_x2cli), so one comptest drives either.

    atf_x2cli.py -gw:<gateways> [-token:TOKEN] [-cwd:DIR]

The requests name streams as the opens named them, a name without a leading
slash under -cwd, and the events print them the same way.  Ids are the app's
request ids, which the test picks:

    open <id> <mode> <stream> [<replica>]  open STREAM in MODE (read, lane, append, held, standby)
    end <id>                               end the open request ID
    fetch <id> <stream> <beg> [<end>]      read STREAM from BEG to END, or follow its tail
    abort <id>                             abort the fetch ID
    pub <stream> <text>...                 publish each TEXT as one record, at the next seqnos
    fill <stream> <n> <bytes>              publish N records of BYTES bytes each, at the next seqnos
    replay <stream> <from>                 publish again every record from seqno FROM on
    seek <stream> <seq>                    publish the next record at seqno SEQ
    puback <id> <stream> <text>            publish TEXT with an ack under request ID
    sync <stream>                          ask where STREAM ends
    close <stream>                         close STREAM
    cmd <id> <text>...                     send TEXT as an x2 command under request ID, as it is
    pubtype <stream> <type> <text>         publish one message of the app's type number TYPE, body TEXT
    appmsg <file>                          register the openacr layout FILE holds

The loop takes the lines of stdin and the events in the order they arrive,
and the handler of each is the C++ driver's function of the same job.  The end
of stdin ends the process.  A reason prints as its number.  When the x2cli
library ends for good, the driver prints ended with the x2.Reason it ended for,
and the process exits with code 1.  The x2cli library refuses some requests
that lib_x2cli carries out, and the call's refusal prints refused.  A pubcredit
refusal is the app's to wait out, so the driver publishes again from the
refused record once PubRoom comes, and holds the requests that arrive
meanwhile, as an app whose publish blocks.  The command line, the gateway names
and the printed values follow the Python x2read and x2write (x2tool)."""

import struct
import sys

from gen import x2_gen

import lib_x2prot
import x2
import x2tool
from x2.loop import MODES
from algo_lib import keyval, ssim_val


class Stream:
    """A stream an open answered: its name, its id, the producer's next seqno
    after a write open, the text of each record published, by seqno, and the
    seqno a pubcredit refusal stopped at, while it waits for PubRoom."""

    def __init__(self, name, sid):
        self.name = name
        self.sid = sid
        self.write = False
        self.next_seq = 0
        self.source = []
        self.room_seq = 0
        self.room_wait = False


class Driver:
    """The driver's state: the streams the opens named, and the app's request
    ids against the test's.  HELD holds the request lines that arrived while a
    stream waits for PubRoom, in order.  DONE says stdin ended, and the driver
    then stops printing events."""

    def __init__(self, cwd):
        self.cwd = cwd
        self.by_name = {}
        self.by_sid = {}
        self.app_id = {}    # the client's request id -> the test's
        self.open_id = {}   # the test's open id -> the client's
        self.fetch_id = {}  # the test's fetch id -> the client's
        self.fetch_of = {}  # a fetch's stream, by the client's id
        self.told = None    # the stream whose gateway close the last event printed
        self.held = []
        self.done = False

    def print(self, event, *fields):
        sys.stdout.write('atf_x2cli.' + event + ''.join(fields) + '\n')
        sys.stdout.flush()

    def full_name(self, name):
        if self.cwd and not name.startswith('/'):
            return self.cwd + '/' + name
        return name

    def shown_name(self, name):
        if self.cwd and name.startswith(self.cwd + '/'):
            return name[len(self.cwd) + 1:]
        return name

    def sid_name(self, sid):
        st = self.by_sid.get(sid)
        return self.shown_name(st.name) if st else str(sid)

    def refuse(self, verb, name):
        self.print('refused', keyval('verb', verb), keyval('name', name))

    def waiting(self):
        return any(st.room_wait for st in self.by_sid.values())

    def release(self, c):
        """Run the requests that a pubcredit wait held, in order, while no
        stream waits."""
        while self.held and not self.waiting():
            self.request(c, self.held.pop(0))

    def publish(self, c, st, text, verb):
        while len(st.source) <= st.next_seq:
            st.source.append('')
        st.source[st.next_seq] = text
        self.send(c, st, st.next_seq, verb)

    def send(self, c, st, seq, verb):
        """Publish the record ST's source holds at seqno SEQ, for the request
        VERB (SendRecord).  A pubcredit refusal keeps the seqno, and PubRoom
        publishes again from there; any other refusal prints."""
        st.next_seq = seq + 1
        if st.room_wait:
            return
        r = c.publish(st.sid, seq, x2.raw(st.source[seq].encode()))
        if r is not None:
            if r.why == x2_gen.Refusal_why_no_room:
                st.room_seq = seq
                st.room_wait = True
            else:
                self.refuse(verb, self.shown_name(st.name))

    def writer(self, name):
        st = self.by_name.get(self.full_name(name))
        return st if st is not None and st.write else None

    def line(self, c, line):
        """Run the request LINE (RunCmd).  A line naming no request prints
        badcmd."""
        line = line.decode('utf-8', 'replace').strip()
        if line and not self.done:
            if self.waiting():
                self.held.append(line)
            else:
                self.request(c, line)

    def end(self, c, err):
        """Stdin ended: the requests are done, and so is the process."""
        self.done = True
        c.leave()

    def request(self, c, line):
        w = line.split()
        verb = w[0] if w else ''

        def arg(i):
            return w[i] if i < len(w) else ''

        def num(word):
            try:
                return int(word)
            except ValueError:
                return 0

        if verb == 'open':
            # a mode the driver does not know reads, as in the C++ driver
            mode = MODES.get(arg(2), x2_gen.Openmode_read)
            replica = arg(4)[0] if arg(4) else 'A'
            rid = c.rid()
            self.app_id[rid] = num(arg(1))
            self.open_id[num(arg(1))] = rid
            if c.open(rid, self.full_name(arg(3)), mode, replica) is not None:
                self.refuse('open', arg(3))
        elif verb == 'end':
            rid = self.open_id.get(num(arg(1)))
            if rid is None or c.close_open(rid) is not None:
                self.refuse('end', arg(1))
        elif verb == 'fetch':
            st = self.by_name.get(self.full_name(arg(2)))
            rid = c.rid()
            end = num(arg(4)) if arg(4) else x2.TAIL
            if st is None or c.fetch(rid, st.sid, num(arg(3)), end,
                                     x2.fetch_flags(acklevel=1)) is not None:
                self.refuse('fetch', arg(2))
                return
            self.app_id[rid] = num(arg(1))
            self.fetch_id[num(arg(1))] = rid
            self.fetch_of[rid] = st
        elif verb == 'abort':
            rid = self.fetch_id.get(num(arg(1)))
            if rid is None or c.abort(rid, b'') is not None:
                self.refuse('abort', arg(1))
        elif verb in ('pub', 'fill', 'replay', 'seek'):
            st = self.writer(arg(1))
            if st is None:
                self.refuse(verb, arg(1))
            elif verb == 'pub':
                for text in w[2:]:
                    self.publish(c, st, text, 'pub')
            elif verb == 'fill':
                for _ in range(num(arg(2))):
                    letter = chr(ord('a') + st.next_seq % 26)
                    self.publish(c, st, letter * num(arg(3)), 'fill')
            elif verb == 'replay':
                for seq in range(num(arg(2)), len(st.source)):
                    self.send(c, st, seq, 'replay')
            else:
                # the next record goes at seqno SEQ, as a producer that restarts
                # from an older checkpoint numbers its records from there
                st.next_seq = num(arg(2))
        elif verb == 'puback':
            st = self.writer(arg(2))
            rid = c.rid()
            if st is None or c.publish_ack(rid, st.sid, x2.raw(' '.join(w[3:]).encode())) is not None:
                self.refuse('puback', arg(2))
                return
            self.app_id[rid] = num(arg(1))
        elif verb == 'sync':
            st = self.by_name.get(self.full_name(arg(1)))
            if st is None or c.sync(st.sid) is not None:
                self.refuse('sync', arg(1))
        elif verb == 'close':
            st = self.by_name.get(self.full_name(arg(1)))
            if st is None or c.close_stream(st.sid) is not None:
                self.refuse('close', arg(1))
        elif verb == 'cmd':
            rid = c.rid()
            msg = x2_gen.UGCmdMsg(request_id=c.request_id(rid), payload=' '.join(w[2:]).encode())
            if c.send(msg) is not None:
                self.refuse('cmd', arg(1))
            else:
                self.app_id[rid] = num(arg(1))
        elif verb == 'pubtype':
            # one message of the app's type number, whose body after the
            # header is the text; a replay sends only the records of pub
            st = self.writer(arg(1))
            if st is None:
                self.refuse('pubtype', arg(1))
                return
            text = ' '.join(w[3:]).encode()
            rec = struct.pack('<II', num(arg(2)) & 0xffffffff, 8 + len(text)) + text
            seq = st.next_seq
            st.next_seq = seq + 1
            if c.publish(st.sid, seq, [rec]) is not None:
                self.refuse('pubtype', self.shown_name(st.name))
        elif verb == 'appmsg':
            # a file that does not read is no layout, as lib_x2cli reads an
            # empty text, and the refusal names the file without its directory
            try:
                with open(arg(1), 'rb') as f:
                    text = f.read()
            except OSError:
                text = b''
            if c.appmsg_register(text) is not None:
                self.refuse('appmsg', arg(1).rsplit('/', 1)[-1])
        else:
            self.print('badcmd', keyval('line', line))

    def event(self, c, e):
        """Print the event E (MsgCb, AuthOkCb, DisconnectCb), keep what the
        requests after it need, and run the requests a pubcredit wait held
        once no stream waits."""
        if not self.done:
            self.print_event(c, e)
            self.release(c)

    def print_event(self, c, e):
        """Print the event E, and keep what the requests after it need."""
        kind = e.kind
        told, self.told = self.told, None
        if kind == 'authok':
            self.print('auth')
        elif kind == 'disconnected':
            self.print('disconnected')
        elif kind == 'opened':
            st = self.by_name.get(e.name)
            if st is None:
                st = Stream(e.name, e.sid)
                self.by_name[e.name] = st
                self.by_sid[e.sid] = st
            if e.write:
                st.write = True
                st.next_seq = e.eof
                st.room_wait = False
            self.print('opened', keyval('request', self.app_id.get(e.rid, 0)),
                       keyval('name', self.shown_name(e.name)),
                       keyval('write', 'Y' if e.write else 'N'), keyval('eof', e.eof))
        elif kind in ('openend', 'fetchend'):
            self.print('end', keyval('request', self.app_id.get(e.rid, 0)), keyval('retcode', e.retcode))
        elif kind == 'records':
            st = self.fetch_of.get(e.rid)
            if st is None:
                return
            # a RawMsg prints its text, and any other message its type
            for rec in e.messages(st.sid):
                typ = struct.unpack_from('<I', rec.payload)[0]
                if typ == x2_gen.RawMsg.TYPE:
                    field = keyval('data', bytes(rec.data).decode('utf-8', 'replace'))
                else:
                    field = keyval('type', typ)
                self.print('record', keyval('name', self.shown_name(st.name)), keyval('seq', rec.seq), field)
        elif kind == 'gap':
            self.print('gap', keyval('name', self.sid_name(e.sid)), keyval('beg', e.beg), keyval('end', e.end))
        elif kind == 'syncend':
            # the C++ driver prints the gateway's answer to a sync and its
            # refusal; a sync that the end of its write role or of the x2cli
            # library took prints nothing
            if e.why == x2_gen.UASyncEndMsg_why_answered:
                self.print('synced', keyval('name', self.sid_name(e.sid)), keyval('eof', e.eof))
            elif e.why == x2_gen.UASyncEndMsg_why_refused:
                self.print('error', keyval('request', 0), keyval('reason', e.reason))
        elif kind == 'writeend':
            if e.why == x2_gen.UAWriteEndMsg_why_refused:
                self.print('error', keyval('request', self.app_id.get(e.rid, 0)), keyval('reason', e.reason))
            elif e.closereason != x2_gen.Closereason_preempted:
                # the gateway's close tells each write holder in turn, and
                # prints once, as the C++ driver prints the close; the Closed of
                # a preempt prints it
                self.told = e.sid
                if told != self.told:
                    self.print('closed', keyval('name', self.sid_name(e.sid)), keyval('reason', e.closereason))
        elif kind == 'closed':
            self.print('closed', keyval('name', self.sid_name(e.sid)), keyval('reason', e.reason))
        elif kind == 'acked':
            self.print('ack', keyval('request', self.app_id.get(e.rid, 0)), keyval('reason', 0))
        elif kind == 'rejected':
            if e.rid in self.app_id:
                self.print('ack', keyval('request', self.app_id[e.rid]), keyval('reason', e.reason))
            else:
                self.print('rejected', keyval('name', self.sid_name(e.sid)), keyval('seq', e.beg),
                           keyval('reason', e.reason))
        elif kind == 'pubroom':
            st = self.by_sid.get(e.sid)
            if st is not None and st.room_wait:
                st.room_wait = False
                seq = st.room_seq
                while seq < len(st.source) and not st.room_wait:
                    self.send(c, st, seq, 'pub')
                    seq += 1
        elif kind == 'appmsg':
            self.print('appmsg', keyval('schema', lib_x2prot.schema_id_text(e.sid)), keyval('local_type', e.local_type),
                       keyval('cluster_type', e.cluster_type), keyval('error', e.error))
        elif kind == 'gwerror':
            self.print('error', keyval('request', self.app_id.get(e.rid, 0)), keyval('reason', e.reason))
        elif kind == 'gwmsg':
            # a request the x2cli library does not format is answered by
            # messages it passes through: a command's output and its end
            typ = struct.unpack_from('<I', e.msg)[0]
            if typ == x2_gen.GUCmdOutputMsg.TYPE:
                out = x2_gen.GUCmdOutputMsg.decode(e.msg)
                logcat = out.logcat.decode() if isinstance(out.logcat, bytes) else out.logcat
                self.print('cmdout', keyval('request', self.app_id.get(out.request_id.value, 0)),
                           keyval('logcat', logcat))
            elif typ == x2_gen.GUEndRequestMsg.TYPE:
                end = x2_gen.GUEndRequestMsg.decode(e.msg)
                self.print('end', keyval('request', self.app_id.get(end.request_id.value, 0)),
                           keyval('retcode', end.retcode))
        elif kind == 'ended' and e.reason != x2_gen.Reason_Success:
            self.print('ended', keyval('reason', e.reason))


def main():
    """Connect, run the requests of stdin and print the events, and exit with
    1 when the x2cli library ended for good or the command line is refused, 0
    at the end of stdin."""
    code = 0
    try:
        cmd = x2tool.parse(sys.argv[1:], ['gw', 'token', 'cwd'])
        gws = x2tool.resolve_gw(cmd.str('gw', ''), 'random')
        opts = x2.Options(','.join(gws), token=cmd.str('token', '') or None, hb=True,
                          pubcredit=True, conn_max_retry=6, conn_timeout=10.0)
        d = Driver(cmd.str('cwd', ''))
        x2.run(opts, d.event, [x2.lines(sys.stdin.buffer, d.line, d.end)])
    except x2tool.ToolError as err:
        print('atf_x2cli.error %s' % ssim_val(str(err)), file=sys.stderr, flush=True)
        code = 1
    except x2.X2Error:
        code = 1
    sys.stdout.flush()
    sys.exit(code)


if __name__ == '__main__':
    main()
