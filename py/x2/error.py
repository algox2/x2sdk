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
# Source: py/x2/error.py
#

"""What a run of the loop raises.  The kind says what happened, and printing one
names that kind, as the Rust and Go clients do for the same failure.

x2.run returns when the x2cli library ends because the app left, and raises one
of these when it ends for another reason (end_error).  An app ends a run with
an error of its own by raising it from a handler or an input function, and
run raises that one instead.
"""

from gen import x2_gen


class X2Error(Exception):
    """The base of every failure this package reports.  Printing one gives `x2:`,
    the kind, and the reason where there is one.  REASON is the x2.Reason value
    the x2cli library ended for, when the run ended that way, and None
    otherwise."""

    kind = ''
    reason = None

    def __str__(self):
        text = self.args[0] if self.args else ''
        return 'x2: %s' % ': '.join(p for p in (self.kind, text) if p)


class Io(X2Error):
    """No gateway answered: the dials ran out.  ADDR is the (host, port) of the
    gateway that failed last, ERROR the socket's error text of that failure,
    and DIAL says that it failed as a dial, where a connection that was up and
    then went says False."""

    def __init__(self, *args, addr=None, error='', dial=False):
        super().__init__(*args)
        self.addr = addr
        self.error = error
        self.dial = dial


class Refused(X2Error):
    """The gateway refused: a login, an open, a request or a record.  EVENT is
    the event that carried the gateway's refusal, when one did: a Rejected
    record, a stream Closed under a read, a writer's WriteEnd, the SyncEnd of a
    sync, or a GwError.  A tool that prints the C++ tool's line for the refusal
    reads it there."""

    kind = 'refused'

    def __init__(self, *args, event=None):
        super().__init__(*args)
        self.event = event


class Protocol(X2Error):
    """The gateway sent what this client cannot decode, another signature or
    another filesystem."""

    kind = 'protocol'


class CkptError(X2Error):
    """A checkpoint reader stopped over a checkpoint it must not take or restore.
    TAG is lib_x2cli's name for the condition, ckpt_no_state for example, and
    the text says what the operator changes.  Restart the reader once the
    condition is fixed, and it resumes from the last cut."""

    kind = 'checkpoint'

    def __init__(self, *args, tag=''):
        super().__init__(*args)
        self.tag = tag


class AdminError(X2Error):
    """A command that the cluster refused.  LINE is the command line that Admin
    sent, STATUS the command's status, and TEXT what the cluster printed on
    stderr for it."""

    kind = 'admin'

    def __init__(self, line, status, text):
        super().__init__('%s: status %d: %s' % (line, status, text.strip()))
        self.line = line
        self.status = status
        self.text = text


class AdminLost(X2Error):
    """A command whose connection was lost before the gateway answered.  The
    command may have run, and a create or an ACL edit is safe to send again."""

    kind = 'admin'

    def __init__(self):
        super().__init__('the connection was lost before the command ended')


def end_error(reason, unreachable, failure, mismatch=None):
    """The error that a run raises when the x2cli library ends for REASON, an
    x2.Reason value, or None when the app left.  UNREACHABLE is the text of how
    the gateways failed before the first login, or None when they did not.
    FAILURE is the loop's last transport failure, (addr, text, dial), or
    None.  MISMATCH, the intended cluster and the one a gateway announced when
    they differ, or None, becomes the error's mismatch."""
    addr, error, dial = failure or (None, '', False)
    ret = None
    if reason == x2_gen.Reason_Gateway_unreachable:
        ret = Io(unreachable or 'the gateway cannot be reached; the dials ran out', addr=addr,
                 error=error, dial=dial)
    elif reason == x2_gen.Reason_Bad_signature:
        ret = Protocol('the gateway refuses this client\'s protocol version or signature')
    elif reason == x2_gen.Reason_Unauthorized:
        ret = Refused('authentication refused')
    elif reason == x2_gen.Reason_Protocol_error:
        ret = Protocol('the gateway broke the protocol')
    elif reason == x2_gen.Reason_Bad_filesystem:
        ret = Protocol('the gateway names another filesystem')
    elif reason != x2_gen.Reason_Success:
        ret = X2Error('the client ended, reason %d' % reason)
    if ret is not None:
        ret.reason = reason
        ret.mismatch = mismatch
    return ret
