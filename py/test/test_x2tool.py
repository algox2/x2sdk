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
# Source: py/test/test_x2tool.py
#

"""What the Python x2read and x2write share with the C++ ones: the command line,
the gateway names, the token, the address of a read, and the lines a refusal
prints; and what each tool's handler does against the scripted gateway of
fakegw, at the moments the C++ tool's hooks act."""

import errno
import io
import os
import signal
import threading
import time
import unittest
from contextlib import redirect_stderr, redirect_stdout

from gen import ams_gen, x2_gen

import algo_lib
import x2
import x2read
import x2tool
import x2write
from test.fakegw import Gateway, Run, read_id, stream_id, txn


def acl_bytes(uid):
    """The binary value of a POSIX access ACL that grants the owner, the uid
    UID, the owning group and the mask rwx, and others r-x: a header u32 2,
    then per entry a u16 tag, a u16 perm and a u32 id."""
    import struct
    entries = ((0x01, 7, 0xffffffff), (0x02, 7, uid), (0x04, 7, 0xffffffff), (0x10, 7, 0xffffffff),
               (0x20, 5, 0xffffffff))
    return struct.pack('<I', 2) + b''.join(struct.pack('<HHI', t, p, i) for t, p, i in entries)


class TestParse(unittest.TestCase):

    def test_parse(self):
        """Parse a command line with a flag, a value, a repeated -stream and a
        positional argument, and check each; check that an option the tool does
        not name is refused, and that the diagnostic options are taken."""
        c = x2tool.parse(['-q', '-gw:0,1', '-stream:/a', '-stream:/b', '/c', '-verbose', '-v', '-d'],
                         ['q', 'gw', 'stream'])
        self.assertTrue(c.bool('q'))
        self.assertEqual(c.str('gw', ''), '0,1')
        self.assertEqual(c.list('stream'), ['/a', '/b'])
        self.assertEqual(c.pos, ['/c'])
        self.assertEqual(c.int('conn_max_retry', 6), 6)
        with self.assertRaises(x2tool.ToolError):
            x2tool.parse(['-schema:lazy'], ['gw'])


class TestOptions(unittest.TestCase):

    def test_options(self):
        """Build the Options of command lines, and check what reaches them:
        1. Build them with no connection options, and check that
           conn_max_retry is 6, conn_backoff 10.0 and conn_timeout 10.0, the
           C++ tools' defaults, with heartbeats.
        2. Build them with -conn_max_retry:0 -conn_backoff:0.25
           -conn_timeout:0, and check all three.
        3. Check that a negative -conn_max_retry, a -conn_backoff that is no
           finite number and a negative -conn_timeout are refused."""
        known = ['gw', 'q', 'conn_max_retry', 'conn_backoff', 'conn_timeout', 'token']
        got = [x2tool.options(x2tool.parse(['-gw:127.0.0.1:1', '-token:t'], known), 'random', 'x2read'),
               x2tool.options(x2tool.parse(['-gw:127.0.0.1:1', '-token:t', '-conn_max_retry:0',
                                            '-conn_backoff:0.25', '-conn_timeout:0'], known),
                              'random', 'x2read')]
        self.assertEqual([(o.conn_max_retry, o.conn_backoff, o.conn_timeout, o.hb, o.token)
                          for o in got],
                         [(6, 10.0, 10.0, True, 't'), (0, 0.25, 0.0, True, 't')])
        for args in (['-conn_max_retry:-1'], ['-conn_backoff:soon'], ['-conn_backoff:inf'],
                     ['-conn_backoff:nan'], ['-conn_timeout:-1'], ['-conn_timeout:never']):
            with self.assertRaises(x2tool.ToolError):
                x2tool.options(x2tool.parse(['-gw:127.0.0.1:1'] + args, known), 'random', 'x2read')


class TestResolveGw(unittest.TestCase):

    def test_resolve_gw(self):
        """Resolve gateway names that need no instance, and check that a
        host:port comes back as given, that a policy word names no gateway and |
        joins gateways, and that a node index takes the host:port whenever x2cfg
        prints its ip, even an empty one, as a local instance does; check that a
        gateway serving a socket file alone is refused, since the Python client
        dials TCP alone."""
        self.assertEqual(x2tool.resolve_gw('127.0.0.1:8850', 'random'), ['127.0.0.1:8850'])
        self.assertEqual(x2tool.resolve_gw('home,127.0.0.1:2|127.0.0.1:3,127.0.0.1:1', 'random'),
                         ['127.0.0.1:2', '127.0.0.1:3', '127.0.0.1:1'])
        var = {'x200ip': '10.0.0.1', 'x200port': '8850', 'x2l10path': 'temp/x.sock',
               'x220ip': '', 'x220port': '13001'}
        self.assertEqual(x2tool.resolve_short('0', var), '10.0.0.1:8850')
        self.assertEqual(x2tool.resolve_short('2', var), ':13001')
        # the ext plane's address comes first, as lib_x2cli's for the C++ tools
        plane = {'x240ip': '10.0.0.4', 'x240netextip': '192.0.2.4', 'x240port': '8854'}
        self.assertEqual(x2tool.resolve_short('4', plane), '192.0.2.4:8854')
        with self.assertRaises(x2tool.ToolError):
            x2tool.resolve_short('1', var)


class TestToken(unittest.TestCase):

    def test_principal_token(self):
        """Pick a principal's token from the instance's variables and from a
        token file, and check that the instance's token wins on its own
        cluster, that the file's row must name the principal and the cluster,
        and that an unnamed instance gives no token of its own."""
        home = ('x2db.token  token:fromhome  user:root  hash:""  env:dev1\n'
                'x2db.token  token:other  user:root  hash:""  env:prod\n'
                'x2db.token  token:"a b"  user:bob  env:dev1\n')
        var = {'x2env': 'dev1', 'x2token_root': 'frominst'}
        self.assertEqual(x2tool.principal_token('root', 'dev1', var, home), 'frominst')
        self.assertEqual(x2tool.principal_token('root', 'prod', var, home), 'other')
        self.assertEqual(x2tool.principal_token('bob', 'dev1', var, home), 'a b')
        self.assertEqual(x2tool.principal_token('carol', 'dev1', var, home), '')
        self.assertEqual(x2tool.principal_token('root', '', {'x2token_root': 'frominst'}, home), '')

    def test_cred_masked(self):
        """Print a Cred, and check that it shows the token's id and masks its
        secret, so an exception or a failed assertion carries no credential."""
        shown = repr(x2tool.Cred('x2-abc.secret', 'dev'))
        self.assertIn('x2-abc.***', shown)
        self.assertNotIn('secret', shown)

    def test_token(self):
        """Pick the token of command lines that name no principal or name one
        through an address, and check that -token wins, that X2TOKEN stands in
        for an unnamed principal, and that a principal with an address-named
        gateway and no -env or X2ENV names no cluster, so no stored token goes
        out (noenv)."""
        saved = os.environ.get('X2TOKEN')
        saved_env = os.environ.pop('X2ENV', None)
        os.environ['X2TOKEN'] = 'fromenv'
        try:
            known = ['gw', 'token', 'user', 'r']
            self.assertEqual(x2tool.token(x2tool.parse(['-token:outright', '-r'], known), 'random'),
                             x2tool.Cred('outright'))
            self.assertEqual(x2tool.token(x2tool.parse([], known), 'random'), x2tool.Cred('fromenv'))
            for args in (['-r', '-gw:127.0.0.1:1'], ['-user:bob', '-gw:0,127.0.0.1:1']):
                self.assertEqual(x2tool.token(x2tool.parse(args, known), 'random'), x2tool.Cred(noenv=True))
        finally:
            if saved_env is not None:
                os.environ['X2ENV'] = saved_env
            if saved is None:
                del os.environ['X2TOKEN']
            else:
                os.environ['X2TOKEN'] = saved
        var = {'x200port': '10002', 'x200ip': '', 'x201port': '10012', 'x201ip': '10.0.0.5',
               'x2l00path': '/run/x2/gw.sock'}
        self.assertTrue(x2tool.instance_gw_q('random', var))
        self.assertTrue(x2tool.instance_gw_q('0,1-2', var))
        self.assertFalse(x2tool.instance_gw_q('0,h:1', var))
        # an address the port vars name is the instance's, as in C++
        self.assertTrue(x2tool.instance_gw_q(':10002', var))
        self.assertTrue(x2tool.instance_gw_q('127.0.0.1:10002|localhost:10002', var))
        self.assertTrue(x2tool.instance_gw_q('10.0.0.5:10012', var))
        # a policy word joined by | is an address, which keeps the stored token
        # home, and the dial list reads each element and term trimmed, as the
        # gate does (gw_terms, lib_x2cli InstallGwList)
        self.assertFalse(x2tool.instance_gw_q('random|0', var))
        self.assertTrue(x2tool.instance_gw_q(' 0 , 1 ', var))
        self.assertEqual(x2tool.resolve_gw('random|127.0.0.1:2, 127.0.0.1:3 ', 'random'),
                         ['random', '127.0.0.1:2', '127.0.0.1:3'])
        # the loopback at a remote gateway's port, and one gateway's host with
        # another's port, reach no gateway of the instance
        self.assertFalse(x2tool.instance_gw_q('localhost:10012', var))
        self.assertFalse(x2tool.instance_gw_q(':10012', var))
        self.assertFalse(x2tool.instance_gw_q('10.0.0.5:10002', var))
        # an empty element names nothing, and an element is read trimmed
        self.assertTrue(x2tool.instance_gw_q('0,', var))
        self.assertTrue(x2tool.instance_gw_q('0, 1', var))
        self.assertTrue(x2tool.instance_gw_q('/run/x2/gw.sock', var))
        self.assertFalse(x2tool.instance_gw_q('203.0.113.5:10002', var))
        self.assertFalse(x2tool.instance_gw_q('127.0.0.1:10003', var))

    def test_acl_absent_err(self):
        """Judge the errors an ACL probe may fail with, and check that only an
        absent or unsupported attribute reads as no ACL (lib_x2cli
        AclAbsentErrQ), so the instance judge fails closed:
        1. Check that ENOENT and ENOTSUP read as no ACL.
        2. Check that EACCES and EIO do not."""
        import errno
        self.assertTrue(x2tool.acl_absent_err(errno.ENOENT))
        self.assertTrue(x2tool.acl_absent_err(errno.ENOTSUP))
        self.assertFalse(x2tool.acl_absent_err(errno.EACCES))
        self.assertFalse(x2tool.acl_absent_err(errno.EIO))

    def test_instance_refused(self):
        """Judge instance directories that other accounts may or may not
        write, as lib_x2cli's GetInitdir judges them (InstanceRefusedPath):
        1. Make an instance below a fresh directory and check that it passes.
        2. Check that the instance directory o+w is refused, as itself.
        3. Check that its parent o+w is refused, as the parent.
        4. Check that a sticky parent o+w passes above an entry the user owns.
        5. Check that a var.ssim o+w is refused, as the file.
        6. Link an own directory's entry data to a data directory under a
           world-writable parent, and check that the parent is refused.  Link
           another own directory's data to the link cur in that parent, cur
           leading to an own release, and check that the parent is refused:
           the directory holding an intermediate link is judged.  Link a third
           directory's data through the link named by the byte 0xff, which is
           no UTF-8, to the data under the world-writable parent, and check
           that the parent is refused: the walk follows a target as bytes.
        7. Point temp/x2dir at a link to an own instance, and check that
           initdir returns the resolved path.
        8. Make temp a link to a directory under a world-writable parent,
           holding a pointer to the own instance, and check that initdir
           refuses: temp is judged where it leads.
        9. Give an own directory at mode 0775 an access ACL that grants another
           uid rwx (set as the binary xattr), and check that path_refusal
           names the ACL; skip the step when the file system takes no ACL.
        10. Where no ACL is read (macOS's os has no getxattr), check that the
            0775 directory is refused with the chmod remedy.
        11. Check the private-group rule on its own."""
        import tempfile
        base = os.path.realpath(tempfile.mkdtemp(prefix='pyx2tool-own-'))
        inst = os.path.join(base, 'inst')
        os.makedirs(os.path.join(inst, 'data/atfdb'))
        var = os.path.join(inst, 'data/atfdb/var.ssim')
        with open(var, 'w') as f:
            f.write('atfdb.var  var:x2env  value:env1\n')
        os.chmod(base, 0o700)
        os.chmod(inst, 0o755)
        os.chmod(var, 0o644)
        try:
            self.assertEqual(x2tool.instance_refused_path(inst), '')
            os.chmod(inst, 0o777)
            self.assertEqual(x2tool.instance_refused_path(inst), inst)
            self.assertIn('chmod g-w,o-w', x2tool.path_refusal(inst))
            os.chmod(inst, 0o755)
            os.chmod(base, 0o777)
            self.assertEqual(x2tool.instance_refused_path(inst), base)
            os.chmod(base, 0o1777)
            self.assertEqual(x2tool.instance_refused_path(inst), '')
            os.chmod(base, 0o700)
            os.chmod(var, 0o666)
            self.assertEqual(x2tool.instance_refused_path(inst), var)
            os.chmod(var, 0o644)
            opendir = os.path.join(base, 'open')
            os.makedirs(os.path.join(opendir, 'inst2/data/atfdb'))
            os.chmod(opendir, 0o777)
            linked = os.path.join(base, 'linked')
            os.makedirs(linked)
            os.symlink(os.path.join(opendir, 'inst2/data'), os.path.join(linked, 'data'))
            self.assertEqual(x2tool.instance_refused_path(linked), opendir)
            rel = os.path.join(base, 'rel')
            os.makedirs(os.path.join(rel, 'data/atfdb'))
            os.symlink(os.path.join(rel, 'data'), os.path.join(opendir, 'cur'))
            chained = os.path.join(base, 'chained')
            os.makedirs(chained)
            os.symlink(os.path.join(opendir, 'cur'), os.path.join(chained, 'data'))
            self.assertEqual(x2tool.instance_refused_path(chained), opendir)
            ff = os.fsencode(base) + b'/\xff'
            try:
                os.symlink(os.fsencode(os.path.join(opendir, 'inst2')), ff)
            except OSError as e:
                # macOS's APFS refuses a name that is no UTF-8 (EILSEQ), so there no link is named by the byte
                if e.errno != errno.EILSEQ:
                    raise
                ff = None
            if ff:
                bytelinked = os.path.join(base, 'bytelinked')
                os.makedirs(bytelinked)
                os.symlink(ff + b'/data', os.fsencode(os.path.join(bytelinked, 'data')))
                self.assertEqual(x2tool.instance_refused_path(bytelinked), opendir)
            # a link whose target this account may not read, as /proc/1/cwd is when another
            # account runs pid 1, is refused, as the link
            try:
                os.readlink('/proc/1/cwd')
            except FileNotFoundError:
                pass  # macOS has no /proc
            except OSError:
                self.assertEqual(x2tool.link_walk_refused_path('/proc/1/cwd/x'), '/proc/1/cwd')
            os.chmod(opendir, 0o755)
            os.symlink(inst, os.path.join(base, 'vialink'))
            ptr = os.path.join(base, 'ptr')
            os.makedirs(os.path.join(ptr, 'temp'))
            with open(os.path.join(ptr, 'temp/x2dir'), 'w') as f:
                f.write(os.path.join(base, 'vialink') + '\n')
            cwd = os.getcwd()
            saved = os.environ.pop('X2INITDIR', None)
            os.chdir(ptr)
            try:
                self.assertEqual(x2tool.initdir(), inst)
                tmpopen = os.path.join(base, 'tmpopen')
                os.makedirs(os.path.join(tmpopen, 'temp'))
                with open(os.path.join(tmpopen, 'temp/x2dir'), 'w') as f:
                    f.write(inst + '\n')
                os.chmod(tmpopen, 0o777)
                tmplink = os.path.join(base, 'tmplink')
                os.makedirs(tmplink)
                os.symlink(os.path.join(tmpopen, 'temp'), os.path.join(tmplink, 'temp'))
                os.chdir(tmplink)
                with redirect_stderr(io.StringIO()):
                    self.assertEqual(x2tool.initdir(), '')
                os.chmod(tmpopen, 0o755)
            finally:
                os.chdir(cwd)
                if saved is not None:
                    os.environ['X2INITDIR'] = saved
            acl = os.path.join(base, 'acl')
            os.makedirs(acl)
            os.chmod(acl, 0o775)
            try:
                os.setxattr(acl, 'system.posix_acl_access', acl_bytes(65534))
            except (OSError, AttributeError) as e:  # macOS's os has no setxattr
                print('skip the ACL step: setxattr: %s' % e)
            else:
                self.assertIn('POSIX ACL', x2tool.path_refusal(acl))
            saved_read = x2tool._ACL_READ
            x2tool._ACL_READ = False
            try:
                self.assertIn('chmod g-w,o-w', x2tool.path_refusal(acl))
            finally:
                x2tool._ACL_READ = saved_read
        finally:
            os.chmod(base, 0o700)
            import shutil
            shutil.rmtree(base)
        self.assertTrue(x2tool.private_group_rule_q(5, 'me', 5, 'me', ['me'], [7, 8]))
        self.assertFalse(x2tool.private_group_rule_q(5, 'me', 5, 'me', ['me', 'you'], [7]))
        self.assertFalse(x2tool.private_group_rule_q(5, 'me', 5, 'me', [], [5]))
        self.assertFalse(x2tool.private_group_rule_q(5, 'me', 6, 'me', [], []))
        self.assertFalse(x2tool.private_group_rule_q(5, 'staff', 5, 'me', [], []))

    def test_intended_env(self):
        """Pick a principal's token by the cluster the operator means
        (intended_env), as lib_x2cli picks it:
        1. Name an instance of cluster dev1 by X2INITDIR, holding root's
           token, and a token file holding root's token on prod.
        2. Check that a short -gw takes the instance's token, for dev1.
        3. Check that X2ENV, and then -env, of prod take the token file's prod
           row.
        4. Check that an address -gw names no cluster, so no stored token
           goes out, and that X2ENV, and then -env, of prod name one there.
        5. Drop x2env from the instance, and check that a short -gw with no
           X2ENV names no cluster either (noenv), though the token file holds
           a row with an empty env."""
        import shutil
        import tempfile
        d = tempfile.mkdtemp(prefix='pyx2tool-env-')
        os.makedirs(os.path.join(d, 'inst/data/atfdb'))
        os.makedirs(os.path.join(d, 'home/.x2'))
        var = os.path.join(d, 'inst/data/atfdb/var.ssim')
        with open(var, 'w') as f:
            f.write('atfdb.var  var:x2env  value:dev1\natfdb.var  var:x200ip  value:""\n'
                    'atfdb.var  var:x200port  value:10002\n')
        with open(os.path.join(d, 'inst/data/atfdb/token.ssim'), 'w') as f:
            f.write('x2db.token  user:root  token:frominst\n')
        with open(os.path.join(d, 'home/.x2/token.ssim'), 'w') as f:
            f.write('x2db.token  user:root  token:homeprod  env:prod\n'
                    'x2db.token  user:root  token:homenone  env:""\n')
        saved = {k: os.environ.get(k) for k in ('X2INITDIR', 'X2ENV', 'HOME')}
        os.environ['X2INITDIR'] = os.path.join(d, 'inst')
        os.environ['HOME'] = os.path.join(d, 'home')
        os.environ.pop('X2ENV', None)
        known = ['gw', 'token', 'user', 'r', 'env']

        def tok(*args):
            return x2tool.token(x2tool.parse(list(args), known), 'random')
        try:
            self.assertEqual(tok('-r', '-gw:0'), x2tool.Cred('frominst', 'dev1'))
            os.environ['X2ENV'] = 'prod'
            self.assertEqual(tok('-r', '-gw:0'), x2tool.Cred('homeprod', 'prod'))
            del os.environ['X2ENV']
            self.assertEqual(tok('-r', '-gw:0', '-env:prod'), x2tool.Cred('homeprod', 'prod'))
            self.assertEqual(x2tool.intended_env(x2tool.parse(['-gw:203.0.113.5:10002'], known), '203.0.113.5:10002'), '')
            self.assertEqual(x2tool.intended_env(x2tool.parse(['-gw:127.0.0.1:10002'], known), '127.0.0.1:10002'), 'dev1')
            self.assertEqual(tok('-r', '-gw:203.0.113.5:10002'), x2tool.Cred(noenv=True))
            os.environ['X2ENV'] = 'prod'
            self.assertEqual(tok('-r', '-gw:203.0.113.5:10002'), x2tool.Cred('homeprod', 'prod'))
            del os.environ['X2ENV']
            self.assertEqual(tok('-r', '-gw:203.0.113.5:10002', '-env:prod'), x2tool.Cred('homeprod', 'prod'))
            with open(var, 'w') as f:
                f.write('atfdb.var  var:x200ip  value:""\natfdb.var  var:x200port  value:10002\n')
            self.assertEqual(tok('-r', '-gw:0'), x2tool.Cred(noenv=True))
        finally:
            for k, v in saved.items():
                if v is None:
                    os.environ.pop(k, None)
                else:
                    os.environ[k] = v
            shutil.rmtree(d)

    def test_instance_vars(self):
        """Read an instance's files without x2cfg, and check what the tool takes
        from them:
        1. Write an instance with x2env env1, x2 gateway 0-1 and a token for
           alice, and point X2INITDIR at it.
        2. Check that the port vars hold x2env, the gateway's port and initdir.
        3. Check that the token vars hold alice's token, and that -gw:0-1
           resolves.
        4. Add a token row with a byte that is not UTF-8, and check that
           alice's token still reads.
        5. Point X2INITDIR at an empty directory, and then make its var.ssim
           a directory, and check that each reads no var."""
        import tempfile
        saved = os.environ.get('X2INITDIR')
        with tempfile.TemporaryDirectory() as d, tempfile.TemporaryDirectory() as empty:
            os.makedirs(os.path.join(d, 'data/atfdb'))
            with open(os.path.join(d, 'data/atfdb/var.ssim'), 'w') as f:
                f.write("atfdb.var  var:x2env  value:env1\natfdb.var  var:x201ip  value:''\n"
                        "atfdb.var  var:x201port  value:10002\n")
            with open(os.path.join(d, 'data/atfdb/token.ssim'), 'wb') as f:
                f.write(b'x2db.token  user:alice  token:t0ken\n')
            try:
                os.environ['X2INITDIR'] = d
                var = x2tool.instance_vars()
                self.assertEqual((var['x2env'], var['x201port'], var['initdir']), ('env1', '10002', d))
                self.assertNotIn('x2token_alice', var)
                var = x2tool.instance_vars(token=True)
                self.assertEqual(var['x2token_alice'], 't0ken')
                self.assertEqual(x2tool.resolve_short('0-1', var), ':10002')
                with open(os.path.join(d, 'data/atfdb/token.ssim'), 'ab') as f:
                    f.write(b'x2db.token  user:bob  token:\xff\n')
                self.assertEqual(x2tool.instance_vars(token=True)['x2token_alice'], 't0ken')
                os.environ['X2INITDIR'] = empty
                self.assertEqual(x2tool.instance_vars(token=True), {})
                # a var.ssim that can not be read, here a directory, reads as no file
                os.makedirs(os.path.join(empty, 'data/atfdb/var.ssim'))
                self.assertEqual(x2tool.instance_vars(token=True), {})
            finally:
                if saved is None:
                    del os.environ['X2INITDIR']
                else:
                    os.environ['X2INITDIR'] = saved


class TestAddress(unittest.TestCase):

    def test_address(self):
        """Read the stream addresses of a command line, and check what the
        reader makes of each:
        1. Check that an address with a range keeps its path and its range, and
           that one without a range, or with an empty one, follows from where
           the open says to start, as the C++ x2read reads them.
        2. Run the tool on a malformed key part, a key follow and three bad
           ranges, a number with a character after it among them, and check
           that each exits with 1 and prints the reader's error line."""
        sp = x2read.spec_of('/public/anon@0..2')
        self.assertEqual((sp.name, sp.rng.beg.base, sp.rng.end.base, sp.rng.follow), ('/public/anon', 0, 2, False))
        for text in ('/public/anon', '/public/anon@'):
            sp = x2read.spec_of(text)
            self.assertEqual((sp.name, sp.rng.beg.symbol, sp.rng.follow),
                             ('/public/anon', x2_gen.Seqexpr_symbol_open, True), text)
        cases = [('/public/kv[a', 'x2read.error "bad key address /public/kv[a"\n'),
                 ('/public/kv[a]@..', 'x2read.error "key follow /public/kv[a]@..: read it with the C++ x2read"\n'),
                 ('/public/kv@x..y', 'x2read.error "bad range x..y"\n'),
                 ('/public/t@1x', 'x2read.error "bad range 1x"\n'),
                 ('/public/t@1..2..3', 'x2read.error "bad range 1..2..3"\n')]
        for text, want in cases:
            err = io.StringIO()
            with redirect_stderr(err), self.assertRaises(SystemExit) as ex:
                x2tool.main('x2read', lambda: x2read.run(['-gw:127.0.0.1:1', text]))
            self.assertEqual((ex.exception.code, err.getvalue()), (1, want), text)


class TestRefusal(unittest.TestCase):

    def test_print_refusal(self):
        """Print the line of each refusal the gateway sends, and check that each
        prints as the C++ tool prints it:
        1. Print a rejected record, a preempt of a read, a gateway close and a
           refused reopen told to a writer, a gateway error, and a refused sync.
        2. Check that a stream closed under the tool prints on stdout, and each
           other refusal on stderr.
        3. Print a sync that ended with its write role, and an error with no
           event, and check that each prints nothing."""
        # an event carries the integers of the stream id and the reason
        sid = x2_gen.StreamId()
        sid.part = 2
        sid.stream = 5
        rejected = x2.Rejected(None, sid.value, 7, x2_gen.Reason_Message_too_large)
        closed = x2.Closed(sid.value, x2_gen.Closereason_preempted)
        wclosed = x2.WriteEnd(1, sid.value, x2_gen.UAWriteEndMsg_why_closed,
                              x2_gen.Closereason_partclose, 0, '')
        wrefused = x2.WriteEnd(1, sid.value, x2_gen.UAWriteEndMsg_why_refused, 0,
                               x2_gen.Reason_Unauthorized, 'no')
        gwerror = x2.GwError(1, None, x2_gen.Reason_Unauthorized, 'no')
        srefused = x2.SyncEnd(sid.value, 0, x2_gen.UASyncEndMsg_why_refused,
                              x2_gen.Reason_Unauthorized, 'no')
        cases = [(rejected, '', 'x2write.reject  stream_id:2.5  seq:7  reason:"Message too large"  '
                                'comment:"publish rejected; not recoverable"\n'),
                 (closed, 'x2write.stream_closed  stream_id:2.5  reason:preempted\n', ''),
                 (wclosed, 'x2write.stream_closed  stream_id:2.5  reason:partclose\n', ''),
                 (wrefused, '', 'x2write.gw_error  reason:Unauthorized  text:no\n'),
                 (gwerror, '', 'x2write.gw_error  reason:Unauthorized  text:no\n'),
                 (srefused, '', 'x2write.gw_error  reason:Unauthorized  text:no\n')]
        for e, want_out, want_err in cases:
            out, err = io.StringIO(), io.StringIO()
            with redirect_stdout(out), redirect_stderr(err):
                self.assertTrue(x2tool.print_refusal('x2write', x2.Refused('text', event=e)))
            self.assertEqual((out.getvalue(), err.getvalue()), (want_out, want_err))
        ended = x2.SyncEnd(sid.value, 0, x2_gen.UASyncEndMsg_why_role_ended)
        self.assertFalse(x2tool.print_refusal('x2write', x2.Refused('text', event=ended)))
        self.assertFalse(x2tool.print_refusal('x2write', x2.Refused('no event')))
        self.assertEqual(x2tool.stream_id_text(x2_gen.StreamId().value), 'x')


class TestValues(unittest.TestCase):

    def test_values_print_as_cpp(self):
        """Print doubles, times and proc ids, and check each against what the
        C++ code prints: a double as printf %g does, a local time with its
        nanoseconds and without them, each with its zone offset, the zero time
        as empty, and a proc id with a named process type and with type 0."""
        doubles = [(0, '0'), (6.7e-07, '6.7e-07'), (1234.5678, '1234.57'), (123456, '123456'),
                   (1234567, '1.23457e+06'), (0.0001, '0.0001'), (1.234e-05, '1.234e-05'),
                   (100, '100'), (2.5, '2.5'), (1e21, '1e+21'), (9.9999996, '10')]
        self.assertEqual([algo_lib.double(v) for v, _ in doubles], [want for _, want in doubles])
        sec = 1792940867
        text = algo_lib.untime(sec * 1000000000 + 618956280)
        off = time.localtime(sec).tm_gmtoff
        zone = '%s%02d:%02d' % ('-' if off < 0 else '+', abs(off) // 3600, abs(off) % 3600 // 60)
        self.assertEqual(text, time.strftime('%Y-%m-%dT%H:%M:%S', time.localtime(sec)) + '.61895628' + zone)
        self.assertEqual(algo_lib.untime(sec * 1000000000), text[:19] + zone)
        self.assertEqual(algo_lib.untime(0), '')
        pid = ams_gen.ProcId()
        self.untime_clock_change()
        pid.proctype = ams_gen.Proctype_x2read
        pid.nodeidx = 2
        pid.procidx = 3
        self.assertEqual((x2tool.proc_id_text(pid.value), x2tool.proc_id_text(0)),
                         ('x2read-2-3', '-0-0'))

    def untime_clock_change(self):
        """In America/New_York, print the times around the night the clocks go
        back and the night they go forward, and check each against what
        algo::UnTime_Print prints: every time carries the offset in force, both
        passes of 01:30 included."""
        saved = os.environ.get('TZ')
        os.environ['TZ'] = 'America/New_York'
        time.tzset()
        try:
            first = 1793511000
            cases = [(first - 3600, '2026-11-01T00:30:00-04:00'), (first, '2026-11-01T01:30:00-04:00'),
                     (first + 3600, '2026-11-01T01:30:00-05:00'), (first + 7200, '2026-11-01T02:30:00-05:00'),
                     (1772955000, '2026-03-08T03:30:00-04:00')]
            self.assertEqual([algo_lib.untime(sec * 1000000000) for sec, _ in cases],
                             [want for _, want in cases])
        finally:
            if saved is None:
                del os.environ['TZ']
            else:
                os.environ['TZ'] = saved
            time.tzset()


class TestMain(unittest.TestCase):

    def test_spent_dials_print_no_error_line(self):
        """End a tool's body with spent dials and with another error, and check
        what main prints:
        1. Raise x2.Io from the body, and check exit code 1 and nothing on
           stderr, as the C++ tools print only their connection lines then.
        2. Raise x2.Protocol, and check exit code 1 and the tool's error
           line."""
        cases = [(x2.Io('Connection refused', dial=True), ''),
                 (x2.Protocol('the gateway broke the protocol'),
                  'x2read.error "x2: protocol: the gateway broke the protocol"\n')]
        for raised, want in cases:
            def body():
                raise raised
            err = io.StringIO()
            with redirect_stderr(err), self.assertRaises(SystemExit) as ex:
                x2tool.main('x2read', body)
            self.assertEqual((ex.exception.code, err.getvalue()), (1, want))


class TestX2write(unittest.TestCase):
    """x2write's handler against the scripted gateway.  A lost connection makes
    the x2cli library open the stream again, and x2write judges the eof that
    the reopen answers when the answer arrives, as the C++ x2write does."""

    NAME = '/public/anon'

    def setUp(self):
        """Run x2write's handler on the loop, its input a pipe, and log the
        scripted gateway in.  Its stderr goes to ERR."""
        self.err = io.StringIO()
        self.redirect = redirect_stderr(self.err)
        self.redirect.__enter__()
        self.gw = Gateway()
        rfd, self.wfd = os.pipe()
        self.src = os.fdopen(rfd, 'rb')
        self.w = x2write.Write(self.NAME, x2tool.ConnLog('x2write', True))
        self.w.input = x2.lines(self.src, self.w.line, self.w.end)
        self.w.input.hold()
        self.run_ = Run(x2.Options(self.gw.addr, hb=False, conn_backoff=0), app=self.w.handle,
                        inputs=[self.w.input])
        self.far = self.gw.accept()
        self.far.login()

    def tearDown(self):
        self.run_.leave()
        self.far.close()
        self.gw.close()
        self.src.close()
        if self.wfd is not None:
            os.close(self.wfd)
        self.redirect.__exit__(None, None, None)

    def write(self, data):
        os.write(self.wfd, data)

    def end_input(self):
        os.close(self.wfd)
        self.wfd = None

    def cut(self, eof):
        """Close the client's connection at the gateway, take the next dial, and
        answer the stream's reopen at EOF."""
        self.far.close()
        self.far = self.gw.accept()
        self.far.login()
        self.far.answer_open(stream_id(), eof)

    def close_answer(self):
        """Take the client's close of the stream, and answer it userreq."""
        close = self.far.expect(x2_gen.UGCloseStreamMsg)
        self.far.send(x2_gen.GUCloseStreamMsg(stream_id=close.stream_id,
                                              reason=x2_gen.Closereason(x2_gen.Closereason_userreq)))

    def unverified(self, held, sent):
        """The resume_unverified line the C++ x2write prints for a lane resume
        that answered HELD with SENT published."""
        return ('x2write.resume_unverified  name:%s  held:%d  sent:%d  comment:"a lane eof counts '
                'every writer, so this resume cannot confirm the stream is whole"\n'
                % (self.NAME, held, sent))

    def test_input_waits_for_the_open(self):
        """Write a line before the open ends, and check that x2write takes it
        once the open's end arrives, as the C++ x2write reads its input then:
        1. Write a, and answer the open without its end.
        2. Check that no record goes out; send the end, and check a at the
           open's eof."""
        self.write(b'a\n')
        msg = self.far.expect(x2_gen.UGOpenStreamMsg)
        self.far.send(x2_gen.GUOpenStreamResponseMsg(request_id=msg.request_id,
                                                     stream_id=stream_id(), end_seq=4,
                                                     name=self.NAME.encode()))
        self.assertTrue(self.far.silent(x2_gen.Seqmsg))
        self.far.send(x2_gen.GUEndRequestMsg(request_id=msg.request_id))
        self.assertEqual(self.far.published(1), [(4, b'a')])

    def test_resume_at_sent_publishes_on(self):
        """Resume at the eof the writer reached, and check that x2write says the
        resume is unverified at the answer, and publishes on:
        1. Publish a, and cut the connection.
        2. Answer the reopen at eof 1, the seqno past a, and check the
           resume_unverified line before any more input.
        3. Write b and end the input, and check that b goes out at seqno 1, and
           that the answer to the close ends the run."""
        self.far.answer_open(stream_id(), 0)
        self.write(b'a\n')
        self.assertEqual(self.far.published(1), [(0, b'a')])
        self.cut(1)
        self.run_.wait(lambda e: isinstance(e, x2.Opened) and e.reopen)
        self.assertEqual(self.err.getvalue(), self.unverified(1, 1))
        self.write(b'b\n')
        self.end_input()
        self.assertEqual(self.far.published(1), [(1, b'b')])
        self.close_answer()
        self.assertIsNone(self.run_.join())

    def test_resume_past_sent_publishes_from_the_eof(self):
        """Resume at an eof that a second writer raised past the records of this
        one, and check that x2write publishes on from that eof and replays
        nothing:
        1. Publish a, and cut the connection.
        2. Answer the reopen at eof 3, and publish b.
        3. Check that b goes out at seqno 3, and that stderr holds the
           resume_unverified line."""
        self.far.answer_open(stream_id(), 0)
        self.write(b'a\n')
        self.assertEqual(self.far.published(1), [(0, b'a')])
        self.cut(3)
        self.write(b'b\n')
        self.end_input()
        self.assertEqual(self.far.published(1), [(3, b'b')])
        self.close_answer()
        self.assertIsNone(self.run_.join())
        self.assertEqual(self.err.getvalue(), self.unverified(3, 1))

    def test_resume_below_sent_ends_at_the_gap(self):
        """Resume at an eof below the records the writer published, and check
        that x2write ends at the gap when the answer arrives, with its input
        still open:
        1. Publish a and b, and cut the connection.
        2. Answer the reopen at eof 1, which holds a alone.
        3. Check that the run ends with the C++ x2write's gap line, and that
           the gateway hears no record after the cut."""
        self.far.answer_open(stream_id(), 0)
        self.write(b'a\nb\n')
        self.assertEqual(self.far.published(2), [(0, b'a'), (1, b'b')])
        self.cut(1)
        err = self.run_.join()
        self.assertIsInstance(err, x2tool.ToolExit)
        self.assertEqual(err.line,
                         'x2write.gap  name:%s  held:1  sent:2  nrecord:1  comment:"records '
                         'published into the outage reached no sequencer"' % self.NAME)
        self.assertTrue(self.far.silent(x2_gen.Seqmsg))

    def test_resume_during_the_close(self):
        """Cut the connection while the close waits for its answer, and check
        that x2write takes the reopen, and that the close the x2cli library
        sends again ends the run:
        1. Publish a, end the input, and take the close.
        2. Cut the connection, and answer the reopen at eof 1, the seqno past a.
        3. Answer the close that the client sends again, and check that the run
           ends with one resume_unverified line on stderr."""
        self.far.answer_open(stream_id(), 0)
        self.write(b'a\n')
        self.end_input()
        self.assertEqual(self.far.published(1), [(0, b'a')])
        self.far.expect(x2_gen.UGCloseStreamMsg)
        self.cut(1)
        self.close_answer()
        self.assertIsNone(self.run_.join())
        self.assertEqual(self.err.getvalue(), self.unverified(1, 1))

    def test_gateway_close_ends_the_tool(self):
        """Revoke the stream while x2write waits for input, and check that the
        run ends with the WriteEnd that print_refusal prints as stream_closed."""
        self.far.answer_open(stream_id(), 0)
        self.run_.wait(x2.OpenEnd)
        self.far.send(x2_gen.GUCloseStreamMsg(stream_id=stream_id(),
                                              reason=x2_gen.Closereason(x2_gen.Closereason_revoked)))
        err = self.run_.join()
        self.assertIsInstance(err.event, x2.WriteEnd)
        out = io.StringIO()
        with redirect_stdout(out):
            self.assertTrue(x2tool.print_refusal('x2write', err))
        self.assertEqual(out.getvalue(), 'x2write.stream_closed  stream_id:1.1  reason:revoked\n')

    def test_pubcredit_holds_the_input(self):
        """Publish past a pubcredit grant, and check that x2write keeps the
        records the refusal names, holds its input, and publishes on at
        PubRoom:
        1. Grant 100 bytes on the stream's partition with the open's answer.
        2. Write three lines of 20 bytes, and check that one record goes out.
        3. Raise the grant, end the input, and check the other two at the next
           seqnos, then the close."""
        msg = self.far.expect(x2_gen.UGOpenStreamMsg)
        part = x2_gen.StreamId()
        part.part = 1
        self.far.send(x2_gen.GUPubcreditMsg(stream_id=part, maxbyte=100),
                      x2_gen.GUOpenStreamResponseMsg(request_id=msg.request_id,
                                                     stream_id=stream_id(), end_seq=0,
                                                     name=self.NAME.encode()),
                      x2_gen.GUEndRequestMsg(request_id=msg.request_id))
        self.write(b''.join(b'%s\n' % (c * 20) for c in (b'a', b'b', b'c')))
        self.assertEqual(self.far.published(1), [(0, b'a' * 20)])
        self.assertTrue(self.far.silent(x2_gen.Seqmsg))
        self.far.send(x2_gen.GUPubcreditMsg(stream_id=part, maxbyte=1000))
        self.end_input()
        self.assertEqual(self.far.published(2), [(1, b'b' * 20), (2, b'c' * 20)])
        self.close_answer()
        self.assertIsNone(self.run_.join())


class TestX2read(unittest.TestCase):
    """x2read's handler against the scripted gateway."""

    def test_read_a_range(self):
        """Read @0..2 of a stream whose open answers eof 3, and check the lines,
        the end of the run and the report:
        1. Answer the open at eof 3, and check the fetch of [0, 2).
        2. Send a record of two messages, the second past the range end, and a
           record at 1.
        3. Check that the read prints positions 0 and 1, and that the run ends.
        4. Print the final report, and check that it counts two messages and
           their bytes, and the one login."""
        gw = Gateway()
        out = io.BytesIO()
        log = x2tool.ConnLog('x2read', True)
        rd = x2read.Read([x2read.spec_of('/public/anon@0..2')], 'human', log, out)
        run = Run(x2.Options(gw.addr, hb=False), app=lambda c, e: (log.event(e), rd.handle(c, e)))
        far = gw.accept()
        try:
            far.login()
            far.answer_open(read_id(), 3)
            f = far.expect(x2_gen.UGFetchMsg)
            self.assertEqual((f.beg_seq, f.end_seq), (0, 2))
            far.send(txn(read_id(), 0, [b'zero']), txn(read_id(), 1, [b'one', b'two']))
            self.assertIsNone(run.join())
            self.assertEqual(out.getvalue(), b'zero\none\n')
            rd.final_report()
            rep = report_fields(out.getvalue().split(b'\n')[2].decode())
            self.assertEqual((rep['stream'], rep['tot_msgs'], rep['tot_bytes'], rep['n_connect']),
                             ('/public/anon@0..2', '2',
                              str(len(x2.raw(b'zero')) + len(x2.raw(b'one'))), '1'))
        finally:
            far.close()
            gw.close()

    def test_several_streams(self):
        """Read two streams in one run across a cut connection, and check that
        each read resumes from its own position and that the run ends once both
        ranges are read:
        1. Answer the open of /public/a@..3 at eof 3 and of /public/b@1..eof at
           eof 4, and check the fetches of [0, 3) and [1, 4).
        2. Send a at 0 and h at 1, and cut the connection.
        3. Take the next dial, answer both reopens, and check that the fetches
           go on from 1 and from 2.
        4. Send b and c, and i and j, and check that the run ends, that it
           printed each message once, and that the report counts the 6
           messages and names both streams."""
        gw = Gateway()
        out = io.BytesIO()
        log = x2tool.ConnLog('x2read', True)
        specs = [x2read.spec_of(t) for t in ('/public/a@..3', '/public/b@1..eof')]
        rd = x2read.Read(specs, 'human', log, out)
        run = Run(x2.Options(gw.addr, hb=False, conn_backoff=0),
                  app=lambda c, e: (log.event(e), rd.handle(c, e)))
        sid = {b'/public/a': read_id(1), b'/public/b': read_id(2)}
        eof = {b'/public/a': 3, b'/public/b': 4}

        def answer_opens(far):
            for _ in range(2):
                o = far.expect(x2_gen.UGOpenStreamMsg)
                far.send(x2_gen.GUOpenStreamResponseMsg(request_id=o.request_id,
                                                        stream_id=sid[bytes(o.name)],
                                                        end_seq=eof[bytes(o.name)], name=o.name),
                         x2_gen.GUEndRequestMsg(request_id=o.request_id))

        def fetches(far):
            got = [far.expect(x2_gen.UGFetchMsg) for _ in range(2)]
            return sorted((f.stream_id.stream, f.beg_seq, f.end_seq) for f in got)

        far = gw.accept()
        try:
            far.login()
            answer_opens(far)
            self.assertEqual(fetches(far), [(1, 0, 3), (2, 1, 4)])
            far.send(txn(read_id(1), 0, [b'a']), txn(read_id(2), 1, [b'h']))
            deadline = time.monotonic() + 5
            while out.getvalue().count(b'\n') < 2 and time.monotonic() < deadline:
                time.sleep(0.01)
            far.close()
            far = gw.accept()
            far.login()
            answer_opens(far)
            self.assertEqual(fetches(far), [(1, 1, 3), (2, 2, 4)])
            far.send(txn(read_id(1), 1, [b'b']), txn(read_id(1), 2, [b'c']),
                     txn(read_id(2), 2, [b'i']), txn(read_id(2), 3, [b'j']))
            self.assertIsNone(run.join())
            self.assertEqual(sorted(out.getvalue().split()), [b'a', b'b', b'c', b'h', b'i', b'j'])
            rd.final_report()
            rep = reports(out)[-1]
            self.assertEqual((rep['tot_msgs'], rep['stream'], rep['n_connect']),
                             ('6', '/public/a@..3,/public/b@1..eof', '2'))
        finally:
            far.close()
            gw.close()

    def test_sigterm(self):
        """Send SIGTERM to a read that follows the tail, and check that the run
        ends and prints the final report, as the C++ x2read does:
        1. Run the tool on the main thread on /public/anon with -progress:0.05
           and -format:none, and from another thread answer the open at eof 3
           and send the three messages.
        2. Wait for a progress report with tot_msgs:3, and send this process
           SIGTERM.
        3. Check that the run returns, and that its last report counts the 3
           messages."""
        gw = Gateway()
        out = io.BytesIO()
        errs = []

        def script():
            far = gw.accept()
            try:
                far.login()
                far.answer_open(read_id(), 3)
                far.expect(x2_gen.UGFetchMsg)
                far.send(txn(read_id(), 0, [b'a', b'b']), txn(read_id(), 2, [b'c']))
                deadline = time.monotonic() + 5
                while (not any(r['tot_msgs'] == '3' for r in reports(out))
                       and time.monotonic() < deadline):
                    time.sleep(0.01)
                os.kill(os.getpid(), signal.SIGTERM)
                far.silent(x2_gen.UGFetchMsg, 1)
            except BaseException as e:
                errs.append(e)
                os.kill(os.getpid(), signal.SIGTERM)
            finally:
                far.close()

        th = threading.Thread(target=script, daemon=True)
        th.start()
        try:
            x2read.run(['-gw:' + gw.addr, '-format:none', '-progress:0.05', '-token:t',
                        '/public/anon'], out)
        finally:
            th.join(5)
            gw.close()
        self.assertEqual(errs, [])
        self.assertEqual(reports(out)[-1]['tot_msgs'], '3')

    def test_progress(self):
        """Read with -progress, and check that the reports print at the interval
        with the C++ x2read's fields, and that the final one counts the whole
        run:
        1. Run the tool on @..5 with -progress:0.05, and answer the open at
           eof 3, so the read waits past the eof for two more messages.
        2. Send the records at 0, 1 and 2, and wait for two progress reports
           with tot_msgs:3.  Check that the second one's msg_sec is 0, since no
           message came in its interval.
        3. Send the records at 3 and 4, and check that the run ends.
        4. Check that every report carries the C++ fields in their order and
           names the read, and that elapsed never falls.
        5. Check that the final report counts 5 messages and one login, and that
           its msg_sec runs over the whole run."""
        gw = Gateway()
        out = io.BytesIO()
        done = threading.Event()
        err = []

        def body():
            try:
                x2read.run(['-gw:' + gw.addr, '-q', '-format:none', '-progress:0.05', '-token:t',
                            '/public/anon@..5'], out)
            except BaseException as e:
                err.append(e)
            done.set()

        threading.Thread(target=body, daemon=True).start()
        far = gw.accept()
        try:
            far.login()
            far.answer_open(read_id(), 3)
            far.expect(x2_gen.UGFetchMsg)
            far.send(txn(read_id(), 0, [b'a', b'b']), txn(read_id(), 2, [b'c']))
            deadline = time.monotonic() + 5
            while (sum(r['tot_msgs'] == '3' for r in reports(out)) < 2
                   and time.monotonic() < deadline):
                time.sleep(0.01)
            at3 = [r for r in reports(out) if r['tot_msgs'] == '3']
            self.assertGreaterEqual(len(at3), 2, reports(out))
            self.assertEqual(at3[1]['msg_sec'], '0')
            far.send(txn(read_id(), 3, [b'd', b'e']))
            self.assertTrue(done.wait(5))
            self.assertEqual(err, [])
        finally:
            far.close()
            gw.close()
        reps = reports(out)
        order = ['id', 'stream', 'gw', 'msg_sec', 'mb_sec', 'tot_bytes', 'tot_msgs', 'elapsed',
                 'time', 'n_connect', 'n_disconnect']
        prev = 0.0
        for rep in reps:
            self.assertEqual(list(rep), order)
            self.assertEqual((rep['id'], rep['stream'], rep['gw']),
                             ('x2write-0-0', '/public/anon@..5', gw.addr))
            self.assertGreaterEqual(float(rep['elapsed']), prev)
            prev = float(rep['elapsed'])
        last = reps[-1]
        self.assertEqual((last['tot_msgs'], last['n_connect'], last['n_disconnect']),
                         ('5', '1', '0'))
        self.assertAlmostEqual(float(last['msg_sec']) * prev, 5, delta=0.01)


def report_fields(line):
    """The fields of the report.x2read line LINE, by name in their order, or
    None for another line."""
    parts = line.split('  ')
    if parts[0] != 'report.x2read':
        return None
    return dict(p.partition(':')[::2] for p in parts[1:])


def reports(out):
    """The fields of every report.x2read line that the BytesIO OUT holds."""
    lines = out.getvalue().decode().split('\n')
    return [r for r in map(report_fields, lines) if r is not None]


if __name__ == '__main__':
    unittest.main()
