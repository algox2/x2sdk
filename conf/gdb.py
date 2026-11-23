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
# Target: mdbg (exe) -- Gdb front-end
# Exceptions: NO
# Source: conf/gdb.py -- gdb pretty-printers that mdbg loads
#

import gdb
import os

# add command to list inferiors
class Ps(gdb.Command):
    """List all inferiors with their full command lines."""

    def __init__(self):
        super(Ps, self).__init__("ps",gdb.COMMAND_USER)

    def invoke(self, arg, from_tty):
        for inferior in gdb.inferiors():
            pid = inferior.pid
            if pid is None:
                cmdline = "<no process>"
            else:
                try:
                    with open(f"/proc/{pid}/cmdline", "rb") as f:
                        raw = f.read().decode(errors="replace")
                        # cmdline is null-separated
                        cmdline = " ".join(raw.split("\0")).strip()
                except Exception as e:
                    cmdline = f"<unavailable: {e}>"

            print(f"Inferior {inferior.num} (PID {pid}): {cmdline}")

Ps()
