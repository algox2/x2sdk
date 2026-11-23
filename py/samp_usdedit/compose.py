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
# Target: samp_usdedit (custom) -- The samp_usdedit sample: carts and visitors edit one USD warehouse through X2
# Source: py/samp_usdedit/compose.py
#

"""The composer of the USD demo: read the edit events of every writer in one order,
apply each to the stage, and publish the view rows it moved.

Run it as a native-api userproc, which x2sup starts with a -proc: argument, or by
hand against the local instance that $X2INITDIR names.  Each writer publishes to
its own stream <prefix>/in/<writer>, embedded in the partition -part, and the
composer reads that partition, which holds every writer's events in the order the
partition appender took them.  It writes <prefix>/view, a keyed stream with one
row per USD path that the browser draws (stage.py), so an edit publishes the rows
of the attributes it changed.  A row carries edit, the id <writer>-<n> of the
event that moved it, which also names its author: the writer up to its first -.

A component may name the writer that holds it in its x2:owner attribute.  The
composer then skips every edit of it by another writer, and a writer claims a
component nobody holds by setting x2:owner to its own name.  The composer reads
every writer in one order, so when two claim one box, the first claim holds it.
A claim lapses once its holder made no edit of the component for LEASE_SEC, by
the times X2 sequenced the edits, so every replay decides alike.

An edit of a component's x2:reset resets the stage to its start: the composer
clears every shared layer and every claim, and then applies the edit.  The rows
it publishes take every part back to the base asset, and the reset's own row
tells each reader where in the view the reset stands.

The composer is a pyx2 checkpoint reader (ckpt_run).  Its inputs are the writer
streams, and its one output is the view.  Every -ckpt_sec seconds of sequencing
time, it writes its layers and rows to <prefix>/state as a snapshot, and the cut
/cut/samp_usdedit records where each input was read to.  A composer that starts
restores the last snapshot and reads each input on from the cut.  It emits each
row at the view position it had before the restart, and the gateway drops the
repeats, so the view takes each row once.
"""

import argparse
import json
import sys

import pyx2
from gen import x2_gen
from pxr import Sdf, Tf

import factory
import record
import stage
import writer


# the most bytes a view row or a piece of a snapshot may take, inside the 65,216
# of one record
MAX_RECORD = 60000
# the writers whose streams the composer reads: the carts, env, the quake and the page
WRITER = factory.WRITER + ('env', 'quake', 'web')
# seconds of sequencing time between the composer's reports of its work
REPORT_SEC = 5


def log(*parts):
    """Write one log line to stderr, which the supervisor keeps."""
    print('samp_usdedit.compose ', *parts, file=sys.stderr, flush=True)


def x2_flag(arg):
    """ARG with an x2-style -name:value turned into -name=value, which argparse
    reads, since x2sup appends -proc:<spec> in that form."""
    name, sep, value = arg.partition(':')
    if arg.startswith('-') and sep:
        arg = name + '=' + value
    return arg


def keyed_delete(key):
    """The framed x2.KeyedMsg that deletes KEY."""
    flags = x2_gen.KeyedFlags()
    flags.del_ = True
    msg = x2_gen.KeyedMsg(key=key.encode(), flags=flags)
    buf = bytearray(msg.size())
    msg.encode_into(buf)
    return bytes(buf)


def unloadable(layers):
    """Why LAYERS, usda text by layer name, would fail to load back, or '' when each
    imports.  An event can author a token that Sdf writes unquoted and then refuses
    to read, so a checkpoint is tried before it is published."""
    why = ''
    for name, text in layers.items():
        try:
            Sdf.Layer.CreateAnonymous('.usda').ImportFromString(text)
        except Tf.ErrorException as e:
            # Sdf's message follows the last ' : ' of the error, after the code site
            msg = ' '.join(str(e).rsplit(' : ', 1)[-1].split()).strip("'").strip().replace('"', "'")
            why = why or 'layer:%s  error:"%s"' % (name, msg)
    return why


def snap_pieces(text):
    """TEXT, a snapshot's JSON, in pieces of at most MAX_RECORD bytes, one record
    each.  JSON text is ASCII, so a piece of MAX_RECORD characters takes as many
    bytes, and the snapshot is the pieces joined in order."""
    return [text[i:i + MAX_RECORD] for i in range(0, len(text), MAX_RECORD)]


def newest_snap(recs):
    """The newest whole snapshot among RECS, records of the state stream in order,
    as (out_seq, text, seq_time): the view position it accounts for, its JSON
    joined from its pieces, and the time X2 sequenced its end, in ns.  A snapshot
    runs from an x2.SnapBegMsg to an x2.SnapEndMsg, so one a crash tore, or one
    that started before RECS, is passed over.  None when RECS hold no whole one."""
    ret = None
    run = None
    for rec in recs:
        if rec.type == x2_gen.SnapBegMsg.TYPE:
            run = (x2_gen.SnapBegMsg.decode(rec.msg).out_seq.value, [])
        elif rec.type == x2_gen.RawMsg.TYPE and run is not None:
            run[1].append(bytes(rec.data).decode())
        elif rec.type == x2_gen.SnapEndMsg.TYPE and run is not None:
            ret = (run[0], ''.join(run[1]), rec.seq_time)
            run = None
    return ret


def read_snapshot(conn, prefix):
    """The view as the composer's newest snapshot on PREFIX/state holds it, read
    through CONN: its rows as (key, text) pairs, the view position it accounts
    for, and the time X2 sequenced it, in seconds.  A reader that follows the view
    from that position applies every row since.  With no snapshot yet, the rows are
    none and the position is 0, where the composer's first start writes the view
    from.  The read takes the stream's last 64 records, and four times as many
    each time those hold no whole snapshot, up to the whole stream."""
    path = '%s/state' % prefix
    back = 64
    snap = None
    more = True
    while snap is None and more:
        recs = list(conn.read('%s@-%d..eof' % (path, back)))
        snap = newest_snap(recs)
        more = len(recs) >= back
        back *= 4
    rows = []
    if snap is not None:
        for key, row in json.loads(snap[1])['rows'].items():
            rows.append((key, json.dumps(dict(row, edit=''), separators=(',', ':'))))
    return rows, snap[0] if snap else 0, snap[2] / 1e9 if snap else 0.0


def view_row(rec):
    """The key and the row text of REC, a record of the view, with None for a
    delete, or None when REC is no keyed record."""
    if rec.type != x2_gen.KeyedMsg.TYPE:
        return None
    m = x2_gen.KeyedMsg.decode(rec.msg)
    return bytes(m.key).decode(), None if m.flags.del_ else bytes(rec.data).decode()


def read_tail(conn, prefix, pos, take):
    """Read the view of PREFIX through CONN from position POS to its end, hand each
    row to TAKE as (key, text, seq_time in seconds), and return the open-ended read
    that follows the view from the last record read, since a row read twice holds
    the same value."""
    tail = list(conn.read('%s/view@%d..eof' % (prefix, pos)))
    for rec in tail:
        kv = view_row(rec)
        if kv is not None:
            take(kv[0], kv[1], rec.seq_time / 1e9)
    return conn.read('%s/view@%d..' % (prefix, tail[-1].seq if tail else pos))


def take_view(reader):
    """Every row that READER, an open-ended read of the view, holds now, as (key,
    text, seq_time in seconds) in view order.  An ended read exits the process, and
    the supervisor's restart reads the view again from the newest snapshot."""
    rows = []
    more = True
    while more:
        try:
            batch = reader.next_batch(0)
        except pyx2.Timeout:
            batch = []
        if batch is None:
            sys.exit('samp_usdedit: the view read ended; exiting to read the view again')
        more = len(batch) > 0
        for rec in batch:
            kv = view_row(rec)
            if kv is not None:
                rows.append((kv[0], kv[1], rec.seq_time / 1e9))
    return rows


class Composer:
    """The stage, and the steps of a composer that know nothing of its transport:
    seed the rows already published, apply one event, and publish the rows it
    moved.  A transport supplies emit, which publishes one view row or its delete."""

    def __init__(self, base):
        self.stage = stage.Stage(base)
        self.nfold = 0
        self.nerr = 0
        # events skipped because their writer may not make them (may)
        self.nrefuse = 0
        # the time X2 sequenced the holder's last edit of each claimed component,
        # in ns, by the component's path
        self.touched = {}
        # rows published to the view
        self.nrow = 0

    def emit(self, key, text):
        """Publish TEXT, a row's JSON, under KEY on the view, or a delete of KEY
        when TEXT is None."""
        raise NotImplementedError

    def state(self):
        """The state a checkpoint holds: the USD text of each shared layer by name,
        the rows last reported by key, and when each claimed component was last
        edited by its holder."""
        layers = {name: layer.ExportToString() for name, layer in self.stage.layer.items()}
        rows = {key: row for key, row in self.stage.row.items() if row is not None}
        return {'layers': layers, 'rows': rows, 'touched': dict(self.touched)}

    def restore(self, state):
        """Start from STATE, which state() returned: import each layer's text into the
        shared layer of its name, and record the rows as reported.  Return how many
        rows it holds."""
        for name, text in state['layers'].items():
            self.stage.layer_for(name).ImportFromString(text)
        for key, row in state['rows'].items():
            self.stage.seed(key, row)
        self.touched = dict(state.get('touched', {}))
        return len(state['rows'])

    def may(self, event, t, path, held):
        """Whether the writer of EVENT, which X2 sequenced at T ns, may make it: an
        edit outside every component, or of a component that nobody holds or that
        the writer holds, or the claim of a free component by its own writer, which
        sets the component's x2:owner to the writer's name.  PATH is the path the
        event's key names, and HELD is the (component, writer) that holds it.  Two
        writers that claim one box race, and the claim the partition took first
        holds it.  A claim whose holder made no edit of the component for LEASE_SEC
        has lapsed, and the component is free again, so a page closed mid-drag
        strands no box."""
        comp, owner = held
        writer = event['writer']
        # a claim with no time noted, as one a checkpoint without times restored,
        # starts its lease at the first event that meets it
        lapsed = bool(owner) and t - self.touched.setdefault(str(comp), t) > record.LEASE_SEC * 1e9
        if comp is None or owner == writer:
            return True
        if owner and not lapsed:
            return False
        value = event.get('value')
        return path != '%s.%s' % (comp, record.OWNER) or value is None or value.get('v') == writer

    def touch(self, event, t, held):
        """Note that the edit EVENT, sequenced at T ns, was applied: it renews the
        claim on its component when its writer holds the component, and forgets
        the time of a component that nobody holds any more.  HELD is the
        (component, writer) that holds the event's path after the edit."""
        comp, owner = held
        if comp is not None and owner and owner == event['writer']:
            self.touched[str(comp)] = t
        elif comp is not None and not owner:
            self.touched.pop(str(comp), None)

    def apply(self, event, where, publish=True, t=0):
        """Apply EVENT, a parsed edit event that X2 sequenced at T ns, and publish
        the rows it moved when PUBLISH, stamped with the event's edit id.  WHERE
        names the record in a log line.  An event its writer may not make (may) is
        counted and skipped.  An event the stage refuses is logged and skipped,
        since a restart would meet it again."""
        try:
            path, field, _ = record.parse_key(str(event['key']))
            held = self.stage.holder(path)
            ok = self.may(event, t, path, held)
            if ok and path.endswith('.' + record.RESET):
                self.stage.reset()
                self.touched = {}
            if ok:
                self.stage.fold_value(str(event['layer']), str(event['key']), event.get('value'))
                # a value edit of a property other than x2:owner or x2:reset leaves the holder as it was
                name = path.rpartition('.')[2]
                same = field in ('default', 'timeSamples') and name not in (record.OWNER, record.RESET)
                self.touch(event, t, held if same else self.stage.holder(path))
            else:
                self.nrefuse += 1
        except Exception as e:  # pylint: disable=broad-except
            # any failure is one bad event: skip it so the reading of the rest goes on
            self.nerr += 1
            log('fold_error  %s  key:%s  error:"%s"' % (where, event.get('key', ''), e))
            ok = False
        if ok:
            self.nfold += 1
        if ok and publish:
            rows = self.stage.take_changed()
            # a holder's claim that repeats the owner moves no row; it still goes out,
            # since env reads it as the box still held
            if path.endswith('.' + record.OWNER) and self.stage.row.get(path) is not None \
                    and all(k != path for k, _ in rows):
                rows.append((path, self.stage.row[path]))
            self.publish(rows, record.edit_id(event))

    def publish(self, rows, edit=''):
        """Publish ROWS, (key, row) pairs, to the view, stamped with EDIT, an edit id.
        A row over MAX_RECORD bytes is logged and left out."""
        for path, row in rows:
            text = None if row is None else json.dumps(dict(row, edit=edit), separators=(',', ':'))
            if text is not None and len(text) > MAX_RECORD:
                self.nerr += 1
                log('row_skip  key:%s  bytes:%d' % (path, len(text)))
            else:
                self.emit(str(path), text)
                self.nrow += 1


class X2Composer(Composer):
    """The composer over X2, as a pyx2 checkpoint reader: the writer streams in,
    the view out, and the state in snapshots on <prefix>/state.

    ckpt_run calls its hooks.  on_input applies each event and publishes the rows
    it moved.  Every ckpt_sec seconds of sequencing time it asks for a
    checkpoint, and on_snap writes the
    state (Composer.state) in pieces.  A resume calls on_reset, then on_state with
    each piece of the last snapshot, then on_input from the cut.  The rows emitted
    depend on the inputs alone, so a replay emits each row where it stood."""

    def __init__(self, conn, base, ckpt_sec):
        super().__init__(base)
        self.conn = conn
        self.base = base
        self.ckpt_ns = ckpt_sec * 1e9
        # the pieces of the snapshot a resume reads back, joined at the next input
        self.pieces = []
        # the sequencing time of the last checkpoint; None before the first input
        self.ckpt_t = None
        # input records that hold no event: too big, not JSON, or not this demo's
        self.nskip = 0
        # the work since the last report: its time, events applied and refused, and
        # rows published
        self.report = None

    def emit(self, key, text):
        if text is None:
            self.conn.emit_msg(keyed_delete(key))
        else:
            self.conn.emit_keyed(key, text)

    def on_reset(self):
        """Empty the state, as a resume that restores a snapshot starts."""
        self.__init__(self.conn, self.base, self.ckpt_ns / 1e9)

    def on_state(self, rec):
        """Keep REC, a piece of the snapshot a resume reads back."""
        self.pieces.append(bytes(rec.data).decode())

    def on_snap(self):
        """Write the state as the snapshot's pieces, with sorted keys so a replay
        writes the same bytes.  A snapshot can come before any input after a resume,
        so it first loads the snapshot read back."""
        self.load()
        state = self.state()
        # an x2.SnapReqMsg takes a snapshot without checkpoint()'s check, so one that
        # would not load raises, and the reader restarts from the last cut that loads
        why = unloadable(state['layers'])
        if why:
            raise ValueError('the snapshot would not load back: ' + why)
        for piece in snap_pieces(json.dumps(state, separators=(',', ':'), sort_keys=True)):
            self.conn.publish_snap(piece)

    def load(self):
        """Restore the snapshot that a resume read back, if its pieces wait."""
        if self.pieces:
            nrow = self.restore(json.loads(''.join(self.pieces)))
            self.pieces = []
            log('checkpoint_load  rows:%d' % nrow)

    def state(self):
        """Composer.state and the sequencing time of the last checkpoint, so a resume
        takes its next checkpoint at the input where the first run took it."""
        return dict(super().state(), ckpt_t=self.ckpt_t)

    def restore(self, state):
        self.ckpt_t = state.get('ckpt_t')
        return super().restore(state)

    def on_input(self, rec):
        """Apply REC, a record of a writer stream, and take a checkpoint once
        ckpt_sec of sequencing time passed since the last one."""
        self.load()
        t = rec.seq_time
        self.tally(t)
        if rec.type == x2_gen.RawMsg.TYPE:
            event = record.parse_event(rec.data)
            if event is None:
                self.nskip += 1
            else:
                self.apply(event, 'stream:%s  seq:%d' % (rec.stream, rec.seq), True, t)
        if self.ckpt_t is None:
            self.ckpt_t = t
        if self.ckpt_ns > 0 and t - self.ckpt_t >= self.ckpt_ns:
            self.ckpt_t = t
            self.checkpoint()

    def checkpoint(self):
        """Ask for a checkpoint at this input, unless a layer would fail to load back:
        a restart then starts from the last checkpoint that loads."""
        why = unloadable(self.state()['layers'])
        if why:
            self.nerr += 1
            log('checkpoint_skip  %s' % why)
        else:
            self.conn.checkpoint()

    def tally(self, t):
        """Before the input sequenced at T ns is applied, log the work of the inputs
        since the last report once REPORT_SEC of sequencing time passed since it, and
        start the next report's counts at this input."""
        r = self.report
        if r is not None and t - r['t'] >= REPORT_SEC * 1e9:
            log('follow  events:%d  refused:%d  skipped:%d  errors:%d  rows:%d'
                % (self.nfold - r['fold'], self.nrefuse - r['refuse'], self.nskip - r['skip'],
                   self.nerr - r['err'], self.nrow - r['rows']))
            r = None
        if r is None:
            self.report = {'t': t, 'fold': self.nfold, 'refuse': self.nrefuse, 'skip': self.nskip,
                           'err': self.nerr, 'rows': self.nrow}


def main():
    """Parse the command line, compose until SIGTERM, and return the exit code."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-base', required=True, help='the base USD file, e.g. factory.usda')
    parser.add_argument('-prefix', default='/public/samp_usdedit', help='directory of the writer and view streams')
    parser.add_argument('-part', default='/sys/txn/part-1', help='the partition the writer streams embed in')
    parser.add_argument('-proc', default='', help='native-api userproc spec, which x2sup appends')
    parser.add_argument('-ckpt_sec', type=float, default=10.0, help='seconds between checkpoints; 0 takes none')
    args = parser.parse_args([x2_flag(a) for a in sys.argv[1:]])
    writer.make_streams(args.prefix, args.part, WRITER)
    opts = dict(cut='/cut/samp_usdedit', state=args.prefix + '/state', backoff=0.5,
                inputs=['%s/in/%s' % (args.prefix, name) for name in WRITER], outputs=[args.prefix + '/view'])
    conn = pyx2.Connector(proc=args.proc, **opts) if args.proc else pyx2.Connector(root=True, **opts)
    comp = X2Composer(conn, args.base, args.ckpt_sec)
    # the proc id names this run in the supervisor's userproc table, whose pid is
    # another than the one this process sees in its own pid namespace
    proc_id = dict(f.partition(':')[::2] for f in args.proc.split(',')).get('id', '')
    log('ready  proc_id:%s' % proc_id)
    ret = 0
    try:
        conn.ckpt_run(comp.on_input, comp.on_snap, comp.on_state, comp.on_reset)
    except pyx2.Error as e:
        # the supervisor restarts the composer, which resumes from the last checkpoint
        log('exit  error:"%s"' % e)
        ret = 1
    conn.close()
    return ret

if __name__ == '__main__':
    sys.exit(main())
