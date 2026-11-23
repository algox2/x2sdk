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
# Source: py/test/pyx2_lost.py
#

"""Drive pyx2's cluster commands against the scripted gateway of py/test/fakegw.py,
and print what each call answers.  The gateway refuses one command, then holds the
next one and drops the connection.  The comptest pyx2.Smoke runs it in a process
of its own, since a process holds one Connector.

Usage: pyx2_lost.py, with the directory holding pyx2.so on PYTHONPATH."""

import os
import sys
import threading

import pyx2

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fakegw  # noqa: E402


def serve(gw, lines):
    """Log the client in, refuse its first command, then hold its second and drop
    the connection.  LINES receives each command line the gateway read."""
    conn = gw.accept()
    conn.login()
    lines.append(conn.answer_cmd(fail='acl: permission denied'))
    lines.append(conn.answer_cmd(hold=True))
    conn.close()


def show_error(what, call):
    """Print the exception CALL raises, labelled WHAT, or that it raised none."""
    try:
        call()
        print('%s: no error' % what)
    except pyx2.Timeout as e:
        print('%s: Timeout: %s' % (what, e))
    except pyx2.Error as e:
        print('%s: Error: %s' % (what, e))


def main():
    gw = fakegw.Gateway()
    lines = []
    t = threading.Thread(target=serve, args=(gw, lines), daemon=True)
    t.start()
    c = pyx2.Connector(gw=gw.addr)
    show_error('refused', lambda: c.acl_add('/public/x', 'alice', '+r', 10))
    show_error('dropped', lambda: c.create_stream('/public/x', 10))
    t.join(10)
    print('sent', lines)
    c.close()
    gw.close()


main()
