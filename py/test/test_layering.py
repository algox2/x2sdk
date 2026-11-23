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
# Source: py/test/test_layering.py
#

"""The boundary between the client's two layers (txt/rule/sdk.md), checked on the
source, since Python cannot enforce it.

The x2cli library (x2/x2cli.py) imports only gen and the standard library, and
no socket, clock or thread module, nor any module of the loop.  The loop's
modules (every other module of x2) import from x2.x2cli only public names, and
reach no member of the x2cli library whose name starts with an underscore, so
the loop keeps no protocol state of its own.  A check that finds nothing has to
be able to fail, so each rule also runs on a planted violation.
"""

import ast
import importlib.util
import os
import sys
import sysconfig
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
_PKG = os.path.join(os.path.dirname(_HERE), 'x2')

X2CLI = 'x2.x2cli'
# the names by which the loop holds the x2cli library, or names its class
X2CLI_NAMES = {'cli', 'x2cli', 'X2cli'}
# the standard modules the x2cli library may not use: it holds no socket, clock
# or thread
NO_IO = {'socket', 'select', 'selectors', 'threading', 'asyncio', 'time', 'ssl',
         'multiprocessing', 'subprocess', 'queue'}
# the ports of C++ libraries beside the package that the x2cli library may
# import: algo_lib reads the ssim row an appmsg ask is answered with and formats
# a time without reading the clock, and lib_x2prot computes a layout's id
SHARED = {'algo_lib', 'lib_x2prot'}


def modules():
    """Every module of the package, as (dotted name, path)."""
    out = []
    for root, _, files in os.walk(_PKG):
        for f in files:
            if not f.endswith('.py'):
                continue
            path = os.path.join(root, f)
            rel = os.path.relpath(path, os.path.dirname(_PKG))[:-3].replace(os.sep, '.')
            if rel.endswith('.__init__'):
                rel = rel[:-len('.__init__')]
            out.append((rel, path))
    return out


def _resolve(module, node):
    """The (base, name) pairs an import node in MODULE brings in: for 'from M
    import a, b' both (M, a) and (M, b), and for 'import M' (M, None)."""
    out = []
    if isinstance(node, ast.Import):
        for a in node.names:
            out.append((a.name, None))
        return out
    base = node.module or ''
    if node.level:
        parts = module.split('.')
        if module != 'x2':
            parts = parts[:-1]
        parts = parts[:len(parts) - (node.level - 1)]
        base = '.'.join(parts + ([base] if base else []))
    for a in node.names:
        out.append((base, a.name))
    return out


def _stdlib(top):
    """Whether TOP names a module of the standard library: built into the
    interpreter, or found under its stdlib directory and outside site-packages.
    sys.stdlib_module_names answers this only from Python 3.10, and the package
    supports 3.9."""
    spec = importlib.util.find_spec(top) if top else None
    origin = spec.origin if spec else None
    stdlib = os.path.realpath(sysconfig.get_paths()['stdlib'])
    return top in sys.builtin_module_names or origin in ('built-in', 'frozen') or (
        origin is not None and os.path.realpath(origin).startswith(stdlib + os.sep)
        and 'site-packages' not in origin)


def violations(module, source):
    """The layering rules MODULE's SOURCE breaks, as messages."""
    tree = ast.parse(source)
    out = []
    for node in ast.walk(tree):
        if isinstance(node, (ast.Import, ast.ImportFrom)):
            for base, name in _resolve(module, node):
                full = base if name is None else base + '.' + name
                top = base.split('.')[0]
                if module == X2CLI:
                    if top in NO_IO or (top != 'gen' and top not in SHARED and not _stdlib(top)):
                        out.append('%s: the x2cli library imports %s' % (module, full))
                elif base == X2CLI and name is not None and name.startswith('_'):
                    out.append('%s: the loop imports %s, which is not public' % (module, full))
        elif module != X2CLI and isinstance(node, ast.Attribute):
            v = node.value
            held = (isinstance(v, ast.Name) and v.id in X2CLI_NAMES) or \
                (isinstance(v, ast.Attribute) and v.attr in X2CLI_NAMES)
            if held and node.attr.startswith('_'):
                out.append('%s:%d: the loop reaches the x2cli library member %s'
                           % (module, node.lineno, node.attr))
    return out


class TestLayering(unittest.TestCase):
    def test_the_tree_keeps_the_boundary(self):
        """Check every module of x2 against its layer's rules, and check that
        none breaks one."""
        found = []
        for module, path in modules():
            with open(path) as f:
                found += violations(module, f.read())
        self.assertEqual(found, [])

    def test_every_layer_is_checked(self):
        """Walk the package, and check that it finds the x2cli library and the
        loop, so each rule has modules to check."""
        names = {m for m, _ in modules()}
        self.assertIn(X2CLI, names)
        self.assertTrue({'x2', 'x2.loop', 'x2.aio', 'x2.inputs', 'x2.events'} <= names)

    def test_planted_violations_fail(self):
        """Plant a violation of each rule in a module of its layer, and check
        that each is reported."""
        planted = [
            ('x2.x2cli', 'import socket\n'),
            ('x2.x2cli', 'import time\n'),
            ('x2.x2cli', 'from .loop import Client\n'),
            ('x2.x2cli', 'from . import events\n'),
            ('x2.loop', 'from .x2cli import _Stream\n'),
            ('x2.aio', 'def f(self):\n    return self.cli._streams\n'),
            ('x2.loop', 'def f(cli):\n    cli._end(0)\n'),
            ('x2.events', 'from .x2cli import X2cli\nx = X2cli._frame\n'),
        ]
        for module, source in planted:
            self.assertTrue(violations(module, source), '%s: %r passed' % (module, source))

    def test_public_use_passes(self):
        """Use the x2cli library as the loop may, and check that nothing is
        reported."""
        clean = [
            ('x2.loop', 'from .x2cli import DIAL, HANGUP, Config, X2cli\n'),
            ('x2.loop', 'def f(self):\n    return self.cli.take(), self._apply\n'),
            ('x2.x2cli', 'import struct\nfrom gen import x2_gen\n'),
        ]
        for module, source in clean:
            self.assertEqual(violations(module, source), [], '%s: %r' % (module, source))


if __name__ == '__main__':
    unittest.main()
