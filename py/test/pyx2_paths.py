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
# Source: py/test/pyx2_paths.py
#

"""Drive the pyx2 paths that need a cluster set up for them, and print what each
answers.  The comptest pyx2.Paths runs it once per path.

  pyx2_paths.py tls <gw>   publish and read back over TLS, with a client cert
  pyx2_paths.py avro <gw>  read the fields of an Avro record, loading its schema
  pyx2_paths.py proc -proc:<spec>
                           read over the shm rings of a native-api userproc,
                           which x2sup names in the argument it appends
  pyx2_paths.py stop       wait for an open that never comes, with pyx2bench's
                           SIGTERM handler installed, and end the wait with a
                           SIGTERM

The directory holding pyx2.so is on PYTHONPATH."""

import os
import signal
import sys
import threading

import pyx2


def main():
    mode = sys.argv[1]
    if mode == 'tls':
        c = pyx2.Connector(gw=sys.argv[2], tls='root')
        w = c.write('/public/anon')
        w.publish(b'NIHIL SINE LABORE')
        print('tls flush eof', w.flush(30))
        print('tls read', [rec.data for rec in c.read('/public/anon@0..eof')])
    elif mode == 'avro':
        c = pyx2.Connector(gw=sys.argv[2], schema='lazy')
        for rec in c.read('/public/anon@1..eof'):
            print('avro', rec.field('sym'), rec.field('qty'), rec.field('px'))
    elif mode == 'proc':
        c = pyx2.Connector(proc=sys.argv[2][len('-proc:'):])
        data = [rec.data for rec in c.read('/public/anon@0..eof')]
        print('proc read', len(data), data[0])
        # a read closed before its end holds the stream until that end, which
        # the library hands the app once the cancel is out
        f = c.read('/public/anon@eof..')
        f.wait_open(30)
        f.close()
        print('proc reread', len([rec.data for rec in c.read('/public/anon@0..eof')]))
    elif mode == 'stop':
        # no gateway listens on port 1, so the open waits as long as it takes,
        # and only the handler's exception ends it
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
        import pyx2bench
        signal.signal(signal.SIGTERM, pyx2bench.stop_on_signal)
        c = pyx2.Connector(gw='127.0.0.1:1', retry=1000)
        r = c.read('/public/anon@0..')
        threading.Timer(0.5, lambda: os.kill(os.getpid(), signal.SIGTERM)).start()
        try:
            r.wait_open()
            print('stop: the wait returned')
        except pyx2bench.Stop:
            print('stop: Stop')
    c.close()


main()
