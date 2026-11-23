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
# Source: py/x2/admin.py
#

"""The admin commands: a type that creates path entries and edits their ACLs
with the cluster commands that x2cli sends, path -create and acl.

Admin runs in the loop beside the app (txt/rule/sdk.md).  Each call sends one
command through Client.send under the request id the app picks, and returns at
once.  The app hands every event to handle, which returns the commands that the
event ended, each with the gateway's verdict.

A create of a name that is already there succeeds, so an app whose token may
create can create its streams on every AuthOk; a read-only token is refused
even then.  A lost connection ends every command in flight with
AdminLost, since the gateway drops the answer with the connection.
"""

import struct

import algo_lib
from gen import x2_gen

from . import events as ev
from .error import AdminError, AdminLost
from .x2cli import Refusal


class AdminEnd:
    """A command that ended: its request id RID, and ERR, which is None or the
    error that says why it failed."""

    __slots__ = ('request_id', 'err')

    def __init__(self, request_id, err):
        self.request_id = request_id
        self.err = err

    def __repr__(self):
        return 'AdminEnd(%r, %r)' % (self.request_id, self.err)


class _Cmd:
    """A command in flight: its line, the stderr text the gateway returned for
    it, and the status of its x2rest.Cmdstat footer."""

    def __init__(self, line):
        self.line = line
        self.stderr = []
        self.status = 0

    def output(self, logcat, text):
        """Add one GUCmdOutputMsg of log category LOGCAT and text TEXT: stderr
        text is kept for the error, and the status of an x2rest.Cmdstat line on
        stdout is the command's verdict."""
        if logcat == 'stderr':
            self.stderr.append(text)
        elif logcat == 'stdout':
            for line in text.split('\n'):
                tup = algo_lib.Tuple.read(line)
                if tup.head == 'x2rest.Cmdstat':
                    try:
                        self.status = int(tup.get('status'))
                    except ValueError:
                        self.status = -1

    def err(self):
        """None for a command whose status is 0, and its AdminError otherwise."""
        ret = None
        if self.status != 0:
            ret = AdminError(self.line, self.status, ''.join(self.stderr))
        return ret


class Admin:
    """Creates path entries and edits their ACLs.  Each call takes the Client C
    and the request id RID that the app picked, from c.rid(), and returns the
    Refusal of the call, or None when the command went out.  The Refusal is
    in_use when RID names a command still in flight."""

    def __init__(self):
        self._cmd = {}

    def create_stream(self, c, rid, path):
        """Create the stream PATH, under request id RID."""
        return self._send(c, rid, 'path %s -create' % algo_lib.ssim_val(path))

    def create_dir(self, c, rid, path):
        """Create the directory PATH, under request id RID."""
        return self._send(c, rid, 'path %s -create -t:dir' % algo_lib.ssim_val(path))

    def create_part(self, c, rid, path, npart):
        """Create the directory PATH holding NPART partition streams, which a
        directory open reads as one partitioned stream, under request id RID.
        NPART is an int from 0 to 2**32-1, the range of the u32 that x2cli sends;
        another type raises TypeError and another value ValueError."""
        if isinstance(npart, bool) or not isinstance(npart, int):
            raise TypeError('npart must be an int, not %s' % type(npart).__name__)
        if not 0 <= npart <= 0xFFFFFFFF:
            raise ValueError('npart %d is outside the u32 range 0..4294967295' % npart)
        return self._send(c, rid, 'path %s -create -npart:%d' % (algo_lib.ssim_val(path), npart))

    def create_index(self, c, rid, addr, *fields):
        """Declare the index ADDR, a stream and its index name as
        <stream>:<index>, over each field of FIELDS, under request id RID.  A
        field of an app's message is <schemaid>/<field>, the id of its layout
        and the field's name.  A keyed index is declared on a stream that holds
        no record yet."""
        line = 'index %s -create' % algo_lib.ssim_val(addr)
        for f in fields:
            line += ' -field:%s' % algo_lib.ssim_val(f)
        return self._send(c, rid, line)

    def acl_add(self, c, rid, path, user, perm):
        """Set the rule of principal USER on PATH to PERM, under request id RID.
        PERM adds bits with + and takes them away with -, as "+rw" or "-c".  A %
        in PATH names every entry the pattern matches."""
        return self._send(c, rid, 'acl %s -addperm:%s' % (
            algo_lib.ssim_val(path), algo_lib.ssim_val('%s:%s' % (user, perm))))

    def acl_del(self, c, rid, path, user):
        """Remove the rule of principal USER from PATH, under request id RID."""
        return self._send(c, rid, 'acl %s -delperm:%s' % (
            algo_lib.ssim_val(path), algo_lib.ssim_val(user)))

    def _send(self, c, rid, line):
        """Send LINE as a UGCmdMsg under RID, and hold the command until its
        GUEndRequestMsg.  An RID that names a held command is refused as
        in_use, and a refused send holds nothing."""
        if rid in self._cmd:
            return Refusal(x2_gen.Refusal_why_in_use)
        msg = x2_gen.UGCmdMsg(request_id=c.request_id(rid), payload=line.encode())
        ret = c.send(msg)
        if ret is None:
            self._cmd[rid] = _Cmd(line)
        return ret

    def handle(self, event):
        """Read EVENT and return the list of AdminEnd for the commands it ended.
        A GUCmdOutputMsg adds to its command's verdict, a GUEndRequestMsg ends
        the command, and Disconnected and Ended end every command in flight."""
        ended = []
        if isinstance(event, ev.GwMsg):
            self._gw_msg(event.msg, ended)
        elif isinstance(event, (ev.Disconnected, ev.Ended)):
            for rid in list(self._cmd):
                ended.append(AdminEnd(rid, AdminLost()))
                del self._cmd[rid]
        return ended

    def _gw_msg(self, frame, ended):
        """Read the gateway message FRAME when it answers a held command, and
        append to ENDED the command it ends."""
        typ = ev.msg_type(frame)
        if typ == x2_gen.GUCmdOutputMsg.TYPE:
            out = x2_gen.GUCmdOutputMsg.decode(frame)
            cmd = self._cmd.get(out.request_id.value)
            if cmd is not None:
                cmd.output(bytes(out.logcat).decode(errors='replace'),
                           bytes(out.text).decode(errors='replace'))
        elif typ == x2_gen.GUEndRequestMsg.TYPE:
            end = x2_gen.GUEndRequestMsg.decode(frame)
            cmd = self._cmd.pop(end.request_id.value, None)
            if cmd is not None:
                ended.append(AdminEnd(end.request_id.value, cmd.err()))
