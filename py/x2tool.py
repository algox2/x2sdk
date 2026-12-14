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
# Source: py/x2tool.py
#

"""What the Python x2read and x2write share with the C++ ones, so that a test can
run either with the same command line.  The Python atf_x2cli takes its command
line, gateway names and printed values from here too.

The command line is amc's: an option is -name:value, a bare -name sets a flag,
and an argument without a leading dash fills the positional option.  A tool
names the options it takes, and parse refuses any other, so a command line the
Python tool does not carry out fails at once.  The diagnostic options every amc
tool takes (-verbose or -v, -debug or -d, -trace) are taken and ignored.

A gateway is named as lib_x2cli names one.  A node index ("0"), or a node and
a gateway ("1-3"), resolves through the port variables of the local instance,
which the tool reads from the instance's own files.  A policy word (random,
first, lb, home) names no gateway, and any other name is a host:port.

A tool's connection prints, on stderr and under the tool's name, the lines
lib_x2cli prints of a C++ tool's connection, and a refusal by the gateway
prints the C++ tool's line for it (print_refusal).
"""

import errno
import grp
import math
import os
import pwd
import socket
import sys
import time

from gen import ams_gen, x2_gen

from algo_lib import Tuple, keyval, ssim_val

import x2

_POLICY = ('random', 'first', 'lb', 'home')


class ToolError(Exception):
    """A command line or an environment the tool does not carry out."""


class ToolExit(Exception):
    """An end of the tool that the C++ tool reports with a line of its own.
    LINE is that line, which main prints on stderr before it exits with 1."""

    def __init__(self, line):
        super().__init__(line)
        self.line = line


class Cmdline:
    """A parsed command line: the value of each option given, by name, and the
    positional arguments in order."""

    def __init__(self, opt, pos):
        self.opt = opt
        self.pos = pos

    def str(self, name, dflt):
        """The value of option NAME, or DFLT when the command line leaves it out."""
        return self.opt.get(name, dflt)

    def list(self, name):
        """Every value of the list option NAME, in order."""
        return self.opt[name].split('\n') if name in self.opt else []

    def int(self, name, dflt):
        """Option NAME as an integer, or DFLT when the command line leaves it out."""
        if name not in self.opt:
            return dflt
        try:
            return int(self.opt[name])
        except ValueError:
            raise ToolError('-%s:%s is not an integer' % (name, self.opt[name]))

    def float(self, name, dflt):
        """Option NAME as a finite number, or DFLT when the command line leaves
        it out."""
        if name not in self.opt:
            return dflt
        try:
            ret = float(self.opt[name])
        except ValueError:
            ret = math.nan
        if not math.isfinite(ret):
            raise ToolError('-%s:%s is not a number' % (name, self.opt[name]))
        return ret

    def bool(self, name):
        """Flag NAME, False when the command line leaves it out.  The values amc
        writes and reads are Y, N, true, false, 1 and 0."""
        v = self.opt.get(name)
        if v is None or v in ('N', 'false', '0'):
            return False
        if v in ('Y', 'true', '1'):
            return True
        raise ToolError('-%s:%s is not a flag value' % (name, v))

    def bool_or(self, name, dflt):
        """Flag NAME, or DFLT when the command line leaves it out."""
        return self.bool(name) if name in self.opt else dflt


def parse(args, known):
    """Read ARGS, the arguments after the program name, against KNOWN, the names
    of the options the tool takes, and return the Cmdline.  A bare -name reads
    as -name:Y.  An option outside KNOWN is refused."""
    # every amc tool takes the diagnostic options of algo_lib, and a parent
    # passes its own on to the tools it starts, with -v and -d as their
    # aliases; they change what a C++ tool logs, and nothing it does
    ok = set(known) | {'verbose', 'v', 'debug', 'd', 'trace'}
    opt = {}
    pos = []
    for a in args:
        if not a.startswith('-') or a == '-':
            pos.append(a)
            continue
        name, has, value = a[1:].partition(':')
        if not has:
            value = 'Y'
        if name not in ok:
            raise ToolError('unknown option -%s' % name)
        if name == 'stream' and name in opt:
            # the one list option the tools take: -stream may repeat
            value = opt[name] + '\n' + value
        opt[name] = value
    return Cmdline(opt, pos)


def private_group_rule_q(gid, group_name, owner_gid, owner_name, members, other_gids):
    """True when GID, named GROUP_NAME, is the private group of the owner
    OWNER_NAME, whose primary group is OWNER_GID: GID is that primary group, it
    carries the owner's name, MEMBERS (the group's listed member names) names
    nobody but the owner, and OTHER_GIDS (the primary gid of every other
    account) does not hold GID.  A group write bit for such a group lets no
    other account write.  The name test stands in for a directory service's
    accounts, which the lookup does not list (lib_x2cli PrivateGroupRuleQ)."""
    return gid == owner_gid and group_name == owner_name and all(m == owner_name for m in members) and gid not in other_gids


def _private_group_q(gid):
    """True when GID is the effective user's private group
    (private_group_rule_q), judged on the group's member list and on the
    primary group of every other account the system's account lookup (NSS,
    through pwd and grp) lists, a directory service's included (lib_x2cli
    PrivateGroupQ)."""
    euid = os.geteuid()
    try:
        me = pwd.getpwuid(euid)
        group = grp.getgrgid(gid)
    except KeyError:
        return False
    # a gid that more than one group name maps to is no private group
    # (lib_x2cli GroupEntryN), whichever entry a lookup returns
    if sum(1 for g in grp.getgrall() if g.gr_gid == gid) > 1:
        return False
    others = [p.pw_gid for p in pwd.getpwall() if p.pw_uid != euid]
    return private_group_rule_q(gid, group.gr_name, me.pw_gid, me.pw_name, list(group.gr_mem), others)


# Whether this platform reads a path's POSIX access ACL.  Only Linux's os has
# getxattr; elsewhere (macOS keeps ACLs of its own form) path_refusal refuses
# every group write bit with the chmod remedy, as the TypeScript and Java ports
# do.
_ACL_READ = hasattr(os, 'getxattr')


def acl_absent_err(err):
    """True when ERR, the errno of a failed probe for an ACL, says the path
    carries none: the attribute is absent (ENODATA or ENOATTR, ENOENT) or the
    file system keeps no such attribute (ENOTSUP, EOPNOTSUPP).  Any other error
    (EACCES from an NFSv4 server that denies READ_ACL, EIO) leaves an entry
    granting write possible (lib_x2cli AclAbsentErrQ)."""
    names = ('ENODATA', 'ENOATTR', 'ENOENT', 'ENOTSUP', 'EOPNOTSUPP')
    return err in {getattr(errno, n) for n in names if hasattr(errno, n)}


def _xattr_probe(path, name):
    """1 when PATH carries the extended attribute NAME, with a value or an
    empty one, 0 when it does not (acl_absent_err), and -1 when the probe
    failed otherwise."""
    try:
        os.getxattr(path, name)
        ret = 1
    except OSError as e:
        ret = 0 if acl_absent_err(e.errno) else -1
    return ret


def _acl_probe(path):
    """1 when PATH carries a POSIX access ACL (system.posix_acl_access), 0 when
    it carries none or no ACL is read here (_ACL_READ), and -1 when the probe
    failed (_xattr_probe)."""
    return _xattr_probe(path, 'system.posix_acl_access') if _ACL_READ else 0


def _macos_acl_probe(path):
    """1 when PATH, followed through a link as stat follows it, carries a macOS
    extended ACL (chmod +a) entry that allows any account, the owner's
    included, to write it: to write or append, delete it or a child, change the ACL or
    take ownership; 0 when it carries none, since a deny entry only narrows
    what the mode grants; -1 when the read failed otherwise.  An entry whose
    fields do not read counts as one that allows.  These are the calls of
    lib_x2cli ForeignAclProbe, made in libSystem through ctypes."""
    import ctypes
    vp = ctypes.c_void_p
    lib = ctypes.CDLL('/usr/lib/libSystem.B.dylib', use_errno=True)
    lib.acl_get_file.restype = vp
    lib.acl_get_file.argtypes = [ctypes.c_char_p, ctypes.c_int]
    lib.acl_get_entry.argtypes = [vp, ctypes.c_int, ctypes.POINTER(vp)]
    lib.acl_get_tag_type.argtypes = [vp, ctypes.POINTER(ctypes.c_int)]
    lib.acl_get_permset.argtypes = [vp, ctypes.POINTER(vp)]
    lib.acl_get_perm_np.argtypes = [vp, ctypes.c_int]
    lib.acl_free.argtypes = [vp]
    acl = lib.acl_get_file(os.fsencode(path), 0x100)  # ACL_TYPE_EXTENDED
    ret = 0 if acl or acl_absent_err(ctypes.get_errno()) else -1
    entry, tag, perms = vp(), ctypes.c_int(), vp()
    eid = 0  # ACL_FIRST_ENTRY
    while acl and ret == 0 and lib.acl_get_entry(acl, eid, ctypes.byref(entry)) == 0:
        eid = -1  # ACL_NEXT_ENTRY
        allow = lib.acl_get_tag_type(entry, ctypes.byref(tag)) != 0 or tag.value != 2  # ACL_EXTENDED_DENY
        # ACL_WRITE_DATA, ACL_DELETE, ACL_APPEND_DATA, ACL_DELETE_CHILD, ACL_WRITE_SECURITY, ACL_CHANGE_OWNER
        write = (lib.acl_get_permset(entry, ctypes.byref(perms)) != 0
                 or any(lib.acl_get_perm_np(perms, r) == 1 for r in (1 << 2, 1 << 4, 1 << 5, 1 << 6, 1 << 12, 1 << 13)))
        if allow and write:
            ret = 1
    if acl:
        lib.acl_free(acl)
    return ret


def _foreign_acl_probe(path):
    """1 when PATH carries an ACL that may grant write whatever the mode says
    (lib_x2cli ForeignAclProbe): on Linux an NFSv4 ACL (system.nfs4_acl, or
    system.nfs4_acl_xdr on ZFS with acltype=nfsv4) or a rich ACL
    (system.richacl), whose entries the judge does not read, on macOS an
    extended ACL entry that lets another account write it (_macos_acl_probe);
    0 when it carries none or none is read here; -1 when a probe failed and
    none was found."""
    if sys.platform == 'darwin':
        ret = _macos_acl_probe(path)
    elif _ACL_READ:
        probes = [_xattr_probe(path, n) for n in ('system.nfs4_acl', 'system.nfs4_acl_xdr', 'system.richacl')]
        ret = 1 if 1 in probes else -1 if -1 in probes else 0
    else:
        ret = 0
    return ret


def path_refusal(path):
    """Why the file or directory PATH may hold what another account wrote, or
    an empty string when no other account may write it (lib_x2cli
    PathRefusal): its owner is the effective user or root, other users have no
    write bit, and a group write bit is allowed only for the user's private
    group (_private_group_q) and only with no access ACL (_acl_probe); where no
    ACL is read (_ACL_READ), every group write bit is refused.  A path whose ACL
    a probe could not read is refused.  The reason names the remedy."""
    euid = os.geteuid()
    try:
        st = os.stat(path)
    except OSError:
        return 'it is missing'
    ret = ''
    if st.st_uid != euid and st.st_uid != 0:
        try:
            owner = pwd.getpwuid(st.st_uid).pw_name
        except KeyError:
            owner = 'uid %d' % st.st_uid
        ret = 'another account owns it (%s); name the instance with X2INITDIR' % owner
    elif _foreign_acl_probe(path) == 1:
        ret = ('an ACL lets another account write it, or is an NFSv4 or rich ACL, whose entries this '
               'judge does not read; name the instance with X2INITDIR')
    elif _foreign_acl_probe(path) == -1 or (st.st_mode & 0o020 and _acl_probe(path) == -1):
        # an ACL the probe could not read may hold an entry granting write
        ret = ('its ACL could not be read, and it may let another account write it; name the instance '
               'with X2INITDIR')
    elif st.st_mode & 0o020 and _acl_probe(path) == 1:
        # under an access ACL the group bits show the ACL's mask, so a group
        # write bit says a named user or group may write, whatever the owning
        # group is
        ret = ('a POSIX ACL may let another account write it; run setfacl -b %s, or name the instance '
               'with X2INITDIR' % os.path.abspath(path))
    elif st.st_mode & 0o002 or (st.st_mode & 0o020 and (not _ACL_READ or not _private_group_q(st.st_gid))):
        ret = ('another account may write it; run chmod g-w,o-w %s, or name the instance with '
               'X2INITDIR' % os.path.abspath(path))
    return ret


def _own_path_q(path):
    """True when no other account may write PATH (path_refusal)."""
    return path_refusal(path) == ''


def real_path(path):
    """PATH resolved to its physical form, absolute with every symlink
    followed, or an empty string when it is missing (lib_x2cli RealPath)."""
    return os.path.realpath(path) if os.path.exists(path) else ''


def _sticky_trust_q(d):
    """Whether D is a sticky directory owned by the effective user or root,
    which lets another account rename only its own entries."""
    try:
        st = os.stat(d)
    except OSError:
        return False
    return bool(st.st_mode & 0o1000) and st.st_uid in (os.geteuid(), 0)


def _lookup_own_q(d, entry):
    """Whether no other account may replace ENTRY, a name in the directory D
    (lib_x2cli LookupOwnQ): no other account may write D, or D is a trusted
    sticky directory and ENTRY, as lstat sees it, is owned by the effective
    user or root."""
    try:
        entry_own = os.lstat(entry).st_uid in (os.geteuid(), 0)
    except OSError:
        entry_own = False
    return (_sticky_trust_q(d) and entry_own) or _own_path_q(d)


def link_walk_refused_path(path):
    """The first directory the kernel looks a name up in while it resolves
    PATH that lets another account replace that name, or an empty string when
    none does (lib_x2cli LinkWalkRefusedPath).  The walk resolves PATH as the
    kernel does, from / (a relative PATH from the physical working directory),
    one name at a time, and judges each directory it looks a name up in: every
    directory on PATH, and at every link of a chain, the directories on the
    way to where that link leads, the directories holding the intermediate
    links included.  A name refused in a trusted sticky directory is another
    account's entry, and the walk returns the entry, so the refusal never
    names a shared sticky directory such as /tmp.  A walk that meets more than
    40 links returns the link it stopped at, and so does one that cannot read a
    link's target."""
    refused = ''
    cur = '/'
    rest = path
    if not path.startswith('/'):
        try:
            rest = os.getcwd() + '/' + path
        except OSError:
            # a relative PATH judged from / would judge another tree than the
            # read reaches
            refused, rest = '.', ''
    nlink = 0
    while rest and not refused:
        name, _, rest = rest.partition('/')
        entry = cur.rstrip('/') + '/' + name
        try:
            st = os.lstat(entry)
        except OSError:
            st = None
        if name in ('', '.'):
            pass
        elif name == '..':
            cur = os.path.dirname(cur)
        elif not _lookup_own_q(cur, entry):
            refused = entry if _sticky_trust_q(cur) else cur
        elif st is None:
            rest = ''
        elif (st.st_mode & 0o170000) == 0o120000 and nlink >= 40:
            refused = entry
        elif (st.st_mode & 0o170000) == 0o120000:
            nlink += 1
            try:
                target = os.readlink(entry)
            except OSError:
                # a target the walk cannot read is refused, as the link
                target = ''
            if not target:
                refused = entry
            else:
                if target.startswith('/'):
                    cur = '/'
                rest = target + '/' + rest
        else:
            cur = entry
    return refused


def path_or_ancestor_refused(path):
    """PATH when another account may write where it leads (_own_path_q), else
    the first directory on the way there, at every link of the chain, that
    lets another account replace a name in it (link_walk_refused_path), else
    an empty string (lib_x2cli PathOrAncestorRefused)."""
    return link_walk_refused_path(path) if _own_path_q(path) else path


def instance_refused_path(d):
    """The first path an instance in directory D is read from that another
    account may write, or an empty string when none is (lib_x2cli
    InstanceRefusedPath): D, D/data, D/data/atfdb, and each of var.ssim and
    token.ssim that exists there, each with every directory above where it
    leads (path_or_ancestor_refused)."""
    data = os.path.join(d, 'data')
    atfdb = os.path.join(data, 'atfdb')
    ret = path_or_ancestor_refused(d)
    for path, isdir in ((data, True), (atfdb, True), (os.path.join(atfdb, 'var.ssim'), False),
                        (os.path.join(atfdb, 'token.ssim'), False)):
        there = os.path.isdir(path) if isdir else os.path.isfile(path)
        if not ret and there:
            ret = path_or_ancestor_refused(path)
    return ret


def initdir():
    """The directory of the local instance, found as lib_x2cli finds it
    (GetInitdir): $X2INITDIR, else the path in the temp/x2dir pointer file,
    which x2sup -temp writes, else the current directory, which is where a
    deployed instance runs its tools.  The instance's files name the gateway
    the tool sends its token to, so the two cases that read the working
    directory take an instance only when no other account may write a path it
    is read from: the working directory and every directory above it, the
    pointer and temp/, each with every directory above where it leads, and the
    instance's paths (instance_refused_path).  The
    pointer's directory is returned resolved (real_path), the path the test
    judged.  A
    refused instance is no instance, and the return is empty; when the
    refused directory holds an instance, stderr gets lib_x2cli's
    instance_refused line naming the path and the remedy."""
    ret = os.environ.get('X2INITDIR', '')
    if ret:
        return ret
    pointer = os.path.isfile('temp/x2dir')
    refused = '' if not pointer else '.' if not _own_path_q('.') else link_walk_refused_path('.')
    if pointer and not refused:
        # temp and the pointer are judged where they lead, with every directory
        # above, as an instance file is: either may be a link
        refused = path_or_ancestor_refused('temp') or path_or_ancestor_refused('temp/x2dir')
    found = ''
    if not pointer:
        found = '.'
    elif not refused:
        try:
            with open('temp/x2dir', encoding='utf-8', errors='replace') as f:
                named = f.read().strip()
        except OSError:
            named = ''
        found = real_path(named) if named else ''
        if named and not found:
            refused = named
    if not refused and found:
        refused = instance_refused_path(found)
    if not refused:
        ret = found
    elif pointer or os.path.isfile('data/atfdb/var.ssim'):
        # a refused directory says why only when it holds an instance
        print('lib_x2cli.instance_refused' + keyval('path', refused) + keyval('comment', path_refusal(refused)),
              file=sys.stderr, flush=True)
    return ret


def read_instance_file(path, head):
    """The tuples of the file PATH whose head is HEAD.  A file that is absent
    or unreadable holds none, as lib_x2cli reads one, so every client sees the
    same instance.  A byte that is not UTF-8 reads as U+FFFD, so a bad row
    spoils only itself."""
    ret = []
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            ret = [t for t in (Tuple.read(line) for line in f) if t.head == head]
    except OSError:
        ret = []
    return ret


def instance_vars(token=False):
    """The variables of the local instance, by name, as x2cfg prints them: the
    port variables and the cluster's name (x2env) from the instance's
    data/atfdb/var.ssim, and initdir, the instance directory, when the file
    holds any.  With TOKEN each principal's token from data/atfdb/token.ssim is
    added as x2token_<user>.  An instance-less run, and one whose instance is
    refused (initdir), returns none."""
    d = initdir()
    ret = {}
    if not d:
        return ret
    for t in read_instance_file(os.path.join(d, 'data/atfdb/var.ssim'), 'atfdb.var'):
        if t.get('var'):
            ret[t.get('var')] = t.get('value')
    if ret:
        ret['initdir'] = d
    if token:
        for t in read_instance_file(os.path.join(d, 'data/atfdb/token.ssim'), 'x2db.token'):
            if t.get('user'):
                ret['x2token_' + t.get('user')] = t.get('token')
    return ret


def short_q(name):
    """True when NAME is a node index or a node and a gateway: digits with at
    most one dash."""
    return name != '' and name.count('-') <= 1 and all(c.isdigit() or c == '-' for c in name)


def resolve_short(name, var):
    """The host:port of the gateway NAME, a node index or a node and a gateway,
    from the port variables VAR.  A variable counts when x2cfg prints it, as
    lib_x2cli counts one, so the empty ip of a local instance gives :<port>,
    which dials this host.  The address on the ext plane (x2<n><g>netextip) comes
    first, as the C++ tools ask lib_x2cli for that plane, and the plain one
    serves when there is none.  The Python client dials TCP alone, so a gateway
    that serves the x2 framing on a socket file alone is refused."""
    node, _, proc = name.partition('-')
    key = 'x2' + node + (proc or '0')
    ip = var.get(key + 'netextip', var.get(key + 'ip'))
    if ip is not None and key + 'port' in var:
        return ip + ':' + var[key + 'port']
    if 'x2l' + node + (proc or '0') + 'path' in var:
        raise ToolError('gateway %s serves a socket file alone, which the Python client does not dial' % name)
    raise ToolError('gateway %s: no port variables %sip and %sport' % (name, key, key))


def resolve_gw(spec, dflt):
    """The host:port of each gateway that SPEC, a -gw value, names: a
    comma-separated list whose elements are policy words and gateways, a gateway
    being a node index, a node and a gateway, or a host:port, and several joined
    by | one element.  As in lib_x2cli, the gateways named are the set, in the
    order given, and a list that names none stands for every gateway node of the
    instance, in node order.  A policy word names no gateway; the Python client
    carries no policy, so it dials the set in order.  An empty SPEC reads as
    DFLT."""
    spec = spec or dflt
    var = None
    ret = []
    for name in gw_terms(spec):
        if short_q(name):
            var = var if var is not None else instance_vars()
            ret.append(resolve_short(name, var))
        else:
            ret.append(name)
    if not ret:
        var = var if var is not None else instance_vars()
        node = 0
        while 'x2%d0port' % node in var or 'x2l%d0path' % node in var:
            ret.append(resolve_short(str(node), var))
            node += 1
    if not ret:
        raise ToolError('-gw:%s names no gateway of the local instance' % spec)
    return ret


def gw_terms(spec):
    """The gateway terms SPEC, a -gw value, names, as lib_x2cli InstallGwList
    reads it: comma-separated elements, each read trimmed; an empty element
    names nothing, an element that is a policy word sets the policy and names
    no gateway, and any other element names the terms it joins with |, each read
    trimmed.  A policy word joined with | to another term is a term itself, an
    address.  The dial list (resolve_gw) and the token gate (instance_gw_q) both
    read SPEC here, so the gateways the token may go to are the ones the tool
    dials."""
    return [name.strip() for elem in spec.split(',') if elem.strip() and elem.strip() not in _POLICY
            for name in elem.strip().split('|') if name.strip()]


def instance_gw_q(spec, var):
    """True when every gateway that SPEC, a -gw value, names (gw_terms) is one of
    the local instance's, whose variables are VAR: a node index, a node and a
    gateway, or an address the instance's port variables name
    (instance_addr_q)."""
    return all(short_q(name) or instance_addr_q(name, var) for name in gw_terms(spec))


def loopback_q(host):
    """True when HOST, the host of a dialed address, names the loopback: empty,
    127.0.0.1 or localhost."""
    return host in ('', '127.0.0.1', 'localhost')


def instance_addr_q(term, var):
    """True when TERM, a gateway named by address or socket path, is a gateway
    of the instance whose variables are VAR (lib_x2cli InstanceGwQ): a socket
    path an x2<n><p>path variable holds, or the host:port of one gateway, both
    read from that gateway's variables: its x2<s><n><p>port variable holds the
    port, and the host is the value of one of its ip variables (x2<s><n><p>ip,
    x2<s><n><p>ip_<plane>), or the loopback when one of them is empty or the
    loopback or the gateway has none (lib_x2cli GwVarAddrQ)."""
    host, sep, port = term.rpartition(':')
    if not sep:
        host, port = term, ''
    gw = {k: v for k, v in var.items() if k.startswith('x2')}
    pathq = any(k.endswith('path') and v == term for k, v in gw.items())

    def addr_q(key):
        ips = [v for k, v in gw.items() if k == key + 'ip' or k.startswith(key + 'ip_')]
        return (any(v == host or (loopback_q(host) and loopback_q(v)) for v in ips)
                or (not ips and loopback_q(host)))
    return pathq or any(k.endswith('port') and v == port and addr_q(k[:-4]) for k, v in gw.items())


def principal_token(user, env, var, home):
    """The token of principal USER on the cluster ENV: the token that the
    local instance's variables VAR hold for it (x2token_<user>) when the
    instance's cluster (x2env) is ENV, else the token of the x2db.token row of
    HOME, the text of the user's token file, for USER on ENV, else empty
    (lib_x2cli ResolveToken).  A host that deployed several clusters holds the
    instance tokens of the last one alone."""
    token = var.get('x2token_' + user, '')
    if env and var.get('x2env', '') == env and token:
        return token
    ret = ''
    for line in home.splitlines():
        tup = Tuple.read(line)
        if tup.head == 'x2db.token' and tup.get('user') == user and tup.get('env') == env:
            ret = tup.get('token')
    return ret


def cred_name(user, env):
    """The name under which credd holds the token of principal USER on the
    cluster ENV: x2.<env>.<user> (lib_x2cli GetCredName)."""
    return 'x2.%s.%s' % (env, user)


def credd_token(user, env):
    """The token credd holds for principal USER on the cluster ENV
    (cred_name), else empty: when ENV is empty, when no daemon answers on
    $HOME/.ssh/credd/credd.sock, or when it refuses or holds no such name
    (lib_x2cli TokenFromCredd).  The request is one lib_cred.ShowReq tuple on
    one line; the reply is one lib_cred.Value or lib_cred.Error tuple on one
    line, read within two seconds (lib_cred Request)."""
    ret = ''
    if env:
        path = os.path.join(os.environ.get('HOME', ''), '.ssh', 'credd', 'credd.sock')
        req = 'lib_cred.ShowReq' + keyval('client', 'x2tool') + keyval('name', cred_name(user, env)) + '\n'
        reply = b''
        try:
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
                sock.settimeout(2)
                sock.connect(path)
                sock.sendall(req.encode())
                while b'\n' not in reply:
                    chunk = sock.recv(4096)
                    if not chunk:
                        break
                    reply += chunk
        except OSError:
            reply = b''
        tup = Tuple.read(reply.decode(errors='replace').strip())
        if tup.head == 'lib_cred.Value':
            ret = tup.get('value')
    return ret


def intended_env(cmd, spec):
    """The cluster the tool means to reach, named before any gateway answers
    (lib_x2cli IntendedEnv): the tool's -env, else $X2ENV, else the local
    instance's x2env when SPEC, a -gw value, names the instance's own gateways
    (instance_gw_q).  A gateway named by its address belongs to no known
    cluster, so the return is empty there."""
    ret = cmd.str('env', '') or os.environ.get('X2ENV', '')
    if not ret:
        var = instance_vars()
        if instance_gw_q(spec, var):
            ret = var.get('x2env', '')
    return ret


class Cred:
    """The credential the tool logs in with: TOKEN, the bearer token, empty to
    log in with no credentials; ENV, the cluster a gateway must announce
    before the token goes to it, set when the token is a stored one; and
    NOENV, set when a principal was named but no cluster was, so no stored
    token goes out."""

    __slots__ = ('token', 'env', 'noenv')

    def __init__(self, token='', env='', noenv=False):
        self.token = token
        self.env = env
        self.noenv = noenv

    def __eq__(self, other):
        return (self.token, self.env, self.noenv) == (other.token, other.env, other.noenv)

    def __repr__(self):
        # the secret stays out of every printed form: an exception, an assertion or a debug
        # print shows the token's id alone
        return 'Cred(%r, %r, %r)' % (masked_token(self.token), self.env, self.noenv)


def masked_token(tok):
    """TOK with its secret replaced by ***: the id before the first `.` stays,
    so a log names the token without carrying the credential."""
    return '' if tok == '' else tok.split('.', 1)[0] + '.***'


def token(cmd, dflt):
    """The credential that the tool logs in with, picked as lib_x2cli picks it
    (SetCred, IntendedEnv, ResolveToken).  An explicit -token wins.  Otherwise
    -user, or -r for root, names a principal, and its token is the one the
    local instance holds for it on the intended cluster (intended_env), else
    the one that ~/.x2/token.ssim holds for it there, else the one credd
    holds for it there (credd_token), else empty; a gateway must then
    announce that cluster.  With no intended cluster, no stored
    token goes out (noenv).  With no principal named, the token is $X2TOKEN,
    or empty."""
    user = cmd.str('user', '') or ('root' if cmd.bool('r') else '')
    ret = Cred(cmd.str('token', ''))
    if ret.token == '' and user == '':
        ret = Cred(os.environ.get('X2TOKEN', ''))
    elif ret.token == '':
        spec = cmd.str('gw', '') or dflt
        env = intended_env(cmd, spec)
        home = ''
        try:
            with open(os.path.join(os.environ.get('HOME', ''), '.x2', 'token.ssim')) as f:
                home = f.read()
        except OSError:
            pass
        ret = Cred(noenv=True) if not env else Cred(principal_token(user, env, instance_vars(token=True), home) or credd_token(user, env), env)
    return ret


def _addr_text(addr):
    """The (host, port) gateway ADDR as lib_x2cli prints the address it dialed,
    with 0.0.0.0 for an empty host."""
    return '%s:%d' % (addr[0] or '0.0.0.0', addr[1]) if addr else ''


class ConnLog:
    """What a tool prints about its connections, on stderr and under the tool's
    name TOOL, as lib_x2cli prints them of a C++ tool's connection:

        <tool>.connected  gw:<gw>  path:<path>                a login after the first one
        <tool>.disconnected  gw:<gw>  err:<err>               a connection ended, other than by the tool's leave
        <tool>.connect_error  gw:<gw>  path:<path>  err:<err>  the run ended after its last dial failed

    gw is the gateway's host:port, and err the socket's error, empty when the
    gateway closed the connection or the client hung up a silent one.  QUIET (-q)
    silences the first two lines.  LOGINS counts the logins and DROPS the
    connections lost other than by the tool's leave, which the report of
    x2read prints as n_connect and n_disconnect."""

    def __init__(self, tool, quiet):
        self.tool = tool
        self.quiet = quiet
        self.logins = 0
        self.drops = 0
        self.leaving = False

    def _print(self, line):
        print(line, file=sys.stderr, flush=True)

    def event(self, e):
        """Print the line of event E, when it has one."""
        if isinstance(e, x2.AuthOk):
            if self.logins and not self.quiet:
                self._print(self.tool + '.connected' + keyval('gw', _addr_text(e.addr))
                            + keyval('path', ''))
            self.logins += 1
        elif isinstance(e, x2.Disconnected) and not self.leaving:
            self.drops += 1
            if not self.quiet:
                self._print(self.tool + '.disconnected' + keyval('gw', _addr_text(e.addr))
                            + keyval('err', e.error))

    def leave(self, c):
        """Leave the run as the tool's own close, which prints no disconnected
        line."""
        self.leaving = True
        c.leave()

    def end(self, err):
        """The run ended with ERR: a run whose dials ran out after a failed dial
        prints that dial's connect_error line, whatever -q says, as lib_x2cli
        prints it."""
        if isinstance(err, x2.Io) and err.dial:
            self._print(self.tool + '.connect_error' + keyval('gw', _addr_text(err.addr))
                        + keyval('path', '') + keyval('err', err.error))


def options(cmd, dflt, tool):
    """The x2.Options of the tool TOOL that connects to the gateways CMD's -gw
    names, or DFLT names when CMD has no -gw.  A principal's stored token goes
    with the cluster a gateway must announce to get it, and a principal with
    no cluster prints TOOL's no_env line.  It takes -token, -user, -r,
    -conn_max_retry, -conn_backoff and -conn_timeout from CMD, and heartbeats,
    as the C++ tools do: up to -conn_max_retry passes over the gateways per
    outage, the time before the first login included, a dial of one gateway at
    most once every -conn_backoff seconds, and -conn_timeout seconds for a dial
    to answer, 0 waiting as long as the system does.  The defaults are the C++
    tools': 6 passes, 10 seconds and 10 seconds."""
    retry = cmd.int('conn_max_retry', 6)
    if not 0 <= retry < 1 << 32:
        raise ToolError('-conn_max_retry:%d is not a u32' % retry)
    backoff = cmd.float('conn_backoff', 10.0)
    timeout = cmd.float('conn_timeout', 10.0)
    if timeout < 0:
        raise ToolError('-conn_timeout:%s is below 0' % cmd.str('conn_timeout', ''))
    gws = resolve_gw(cmd.str('gw', ''), dflt)
    cred = token(cmd, dflt)
    if cred.noenv:
        print(tool + '.no_env' + keyval('user', cmd.str('user', '') or 'root')
              + keyval('comment', 'an address -gw names no cluster, so no stored token is sent; '
                       'pass -env:<cluster> or set X2ENV'), file=sys.stderr, flush=True)
    return x2.Options(','.join(gws), token=cred.token or None, hb=True, conn_max_retry=retry,
                      conn_backoff=backoff, conn_timeout=timeout, env=cred.env)


def run(opts, log, handler, inputs=()):
    """Run a tool's HANDLER and INPUTS on the loop with the Options OPTS until
    the run ends.  LOG is the tool's ConnLog, which sees every event before
    HANDLER does."""

    def handle(c, e):
        log.event(e)
        handler(c, e)
    try:
        x2.run(opts, handle, inputs)
    except x2.Io as err:
        log.end(err)
        raise


def proc_id_text(value):
    """The ams.ProcId VALUE, an integer, as the C++ code prints it: its process
    type by name, its node index and its process index, joined by dashes."""
    pid = ams_gen.ProcId(value)
    return '%s-%d-%d' % (ams_gen.Proctype_Print(pid.proctype), pid.nodeidx, pid.procidx)


# the null stream id, whose axes hold the value that marks each one absent
_NULL_SID = x2_gen.StreamId()


def stream_id_text(value):
    """The stream id VALUE, the integer an event carries, in the Dewey
    form part[.stream[.lane]] that the C++ code prints (lib_prot
    x2::StreamId_Print): an absent axis prints as x, and absent trailing axes
    are left out, so a null id prints as x."""
    sid = x2_gen.StreamId(value)
    ret = 'x' if sid.part == _NULL_SID.part else str(sid.part)
    if sid.stream != _NULL_SID.stream:
        ret += '.%d' % sid.stream
    elif sid.lane != _NULL_SID.lane:
        ret += '.x'
    if sid.lane != _NULL_SID.lane:
        ret += '.%d' % sid.lane
    return ret


def print_refusal(tool, err):
    """Print the line that the C++ tool TOOL prints for the gateway's refusal
    behind ERR, and return whether ERR carries one (x2.Refused with an event).
    A gateway close prints stream_closed, from a Closed or from the WriteEnd
    that tells a writer of it.  A gateway error prints gw_error, from a GwError,
    from the WriteEnd of a refused write reopen, or from the SyncEnd of a
    refused sync.  The stream_closed line goes to stdout and the others to
    stderr, where the C++ tools print them."""
    e = getattr(err, 'event', None)
    closed = None
    refused = None
    if isinstance(e, x2.Closed):
        closed = e.reason
    elif isinstance(e, x2.WriteEnd) and e.why == x2_gen.UAWriteEndMsg_why_closed:
        closed = e.closereason
    elif isinstance(e, (x2.GwError, x2.WriteEnd)):
        refused = e
    elif isinstance(e, x2.SyncEnd) and e.why == x2_gen.UASyncEndMsg_why_refused:
        refused = e
    ret = True
    if isinstance(e, x2.Rejected):
        print('%s.reject  stream_id:%s  seq:%d  reason:%s  comment:%s'
              % (tool, stream_id_text(e.sid), e.beg, ssim_val(x2_gen.Reason_Print(e.reason)),
                 ssim_val('publish rejected; not recoverable')), file=sys.stderr, flush=True)
    elif closed is not None:
        print('%s.stream_closed  stream_id:%s  reason:%s'
              % (tool, stream_id_text(e.sid), ssim_val(x2_gen.Closereason_Print(closed))),
              flush=True)
    elif refused is not None:
        print('%s.gw_error  reason:%s  text:%s'
              % (tool, ssim_val(x2_gen.Reason_Print(refused.reason)), ssim_val(refused.text)),
              file=sys.stderr, flush=True)
    else:
        ret = False
    return ret


def main(tool, run):
    """Run the tool TOOL's body RUN, which returns once the work is done, and
    exit: with 1 after printing the line of a ToolExit, the refusal's line or
    the error, else with 0.  A run whose dials ran out (x2.Io) exits with 1
    and prints nothing more, as the C++ tools do: its connection lines, which
    ConnLog printed, say what happened."""
    code = 0
    try:
        run()
    except ToolExit as err:
        print(err.line, file=sys.stderr, flush=True)
        code = 1
    except x2.Io:
        code = 1
    except (x2.X2Error, ToolError, OSError) as err:
        mismatch = getattr(err, 'mismatch', None)
        if mismatch is not None:
            # lib_x2cli In_GUConnectMsg prints this line before it ends for Unauthorized
            print(tool + '.cluster_mismatch' + keyval('intended', mismatch[0]) + keyval('announced', mismatch[1])
                  + keyval('comment', 'the gateway answers for another cluster, so the stored token stays here'),
                  file=sys.stderr, flush=True)
        if not print_refusal(tool, err):
            text = str(err).replace('\\', '\\\\').replace('"', '\\"')
            print('%s.error "%s"' % (tool, text), file=sys.stderr, flush=True)
        code = 1
    sys.stdout.flush()
    sys.exit(code)
