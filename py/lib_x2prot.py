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
# Target: pylib_x2prot (custom) -- The Python port of lib_x2prot: schema ids, openacr layouts, stream addresses and key parts
# Source: py/lib_x2prot.py
#

"""The rules of the C++ lib_x2prot that the Python client and its tools share,
under the C++ names: the id of a payload schema, the rows of an app's openacr
layout, and the reads of a field out of a message.  A layout comes from a
client, so every offset and width a layout gives comes off the wire, and a read
refuses a field that reaches past its message.  No byte outside the message is
read, whatever the layout claims.  The module holds no socket, clock or thread,
so the x2cli library may import it.

The module also holds the stream address of cpp/lib_x2prot/msgrange.cpp,
translated function for function and in the same order.  An address is `<path>[@<range>][:<index>][<key>]...`: the path of a
stream, the positions to read after an `@`, and a key part in brackets.  Its
grammar is in txt/exe/x2read/README.md.  The functions split an address, parse a
position range and resolve it against an open's answer, and turn a key part into
the key range a reader asks for.  Each function has the C++ name in Python's
case.  The types it takes and returns are the generated x2.Keyspec, x2.Seqexpr
and x2.Msgrange of gen.x2_gen.

A function that returns a bool and fills out-parameters in C++ returns a tuple
here: ok first, then the out-parameters in their C++ order.  So
split_key_addr(spec) returns (ok, name, rng, keyspec).  It fills them even when
ok is false, as the C++ function does, so a test sees the same partial key part
for a malformed address.  A function that returns nothing and fills
out-parameters returns them as a tuple.  key_addr_range changes its x2.Keyspec
in place, as the C++ function changes its argument.

A key is bytes in C++.  x2.Keyspec holds a key as a str, so here a key is its
bytes read as UTF-8.  An escape in a bracket decodes to one byte, and a byte
that is no part of a UTF-8 character decodes to U+FFFD.  key_encode writes each
character as its UTF-8 bytes, with control characters, `%` and `]` escaped.  A
str compares by code point, which is the order of its UTF-8 bytes.  So
key_prefix_end raises the last code point by one, past the surrogates, and drops
trailing U+10FFFF where C++ drops trailing 0xff bytes, and key_range_prefix
shortens a key one code point at a time."""

import hashlib
import struct

import algo_lib
from gen import algo_gen, x2_gen, x2db_gen

# the length of ams.MsgHeader, the header that frames every message
HDR_LEN = 8
_HDR = struct.Struct('<II')


def get_schema_id(kind, name, text):
    """Return the id of the schema of x2.Schemakind value KIND, message name
    NAME and text TEXT, each str or bytes (lib_x2prot::GetSchemaId): the first
    128 bits of SHA-256 over the kind's byte, the name, one zero byte and the
    text, as 16 bytes."""
    name = name.encode() if isinstance(name, str) else bytes(name)
    text = text.encode() if isinstance(text, str) else bytes(text)
    return hashlib.sha256(bytes([kind]) + name + b'\0' + text).digest()[:16]


def schema_id_text(sid):
    """Return the 16 bytes SID of a schema id as x2.SchemaId prints them, the
    key /sys/schema stores the schema under."""
    return algo_lib.uuid(sid)


def get_openacr_first_row(text):
    """Return the first row of the openacr layout TEXT, its gendb.msg row: the
    text up to its first newline, or all of it when it holds none
    (lib_x2prot::GetOpenacrFirstRow)."""
    return text.split('\n', 1)[0]


class Msg:
    """The gendb.msg row of an openacr layout: the ctype it lays out, the
    header that frames the message, the app's type number of the message, and
    its fixed length in bytes."""

    def __init__(self, ctype='', payloadhdr='', type=0, len=0):
        self.ctype = ctype
        self.payloadhdr = payloadhdr
        self.type = type
        self.len = len


def _int(text, lo, hi):
    """Return the decimal number TEXT holds when it lies in [LO, HI], 0 for an
    empty TEXT, and None for any other text."""
    if text == '':
        return 0
    digits = text[1:] if text[:1] == '-' else text
    if not digits or not all('0' <= c <= '9' for c in digits):
        return None
    v = int(text, 10)
    return v if lo <= v <= hi else None


def read_msg(line):
    """Return the gendb.msg row LINE holds, or None when LINE holds no such row
    or a type or length that does not read as its number, as
    gendb::Msg_ReadStrptrMaybe refuses it."""
    tup = algo_lib.Tuple.read(line)
    typ = _int(tup.get('type'), 0, 2**64 - 1)
    ln = _int(tup.get('len'), -2**31, 2**31 - 1)
    ok = tup.head == 'gendb.msg' and typ is not None and ln is not None
    return Msg(tup.get('ctype'), tup.get('payloadhdr'), typ, ln) if ok else None


class Msgfield:
    """One gendb.msgfield row of an openacr layout: the field's key,
    <ctype>/<field>, how it is laid out (an algo.Fldtype value), its scalar
    ctype, and its offset, width and aux, whose meaning the layout gives."""

    def __init__(self, msgfield='', fldtype=0, arg='', offset=0, width=0, aux=0):
        self.msgfield = msgfield
        self.fldtype = fldtype
        self.arg = arg
        self.offset = offset
        self.width = width
        self.aux = aux

    def msg(self):
        """The field's ctype, its key up to the last slash, as
        gendb.Msgfield.msg is."""
        i = self.msgfield.rfind('/')
        return self.msgfield[:i] if i >= 0 else ''

    def name(self):
        """The field's name in its ctype, its key after the last slash, as
        gendb.Msgfield.name is."""
        return self.msgfield[self.msgfield.rfind('/') + 1:]


def read_msgfield(line):
    """Return the gendb.msgfield row LINE holds, or None when LINE holds no
    such row, or a layout name, offset, width or aux that does not read, as
    gendb::Msgfield_ReadStrptrMaybe refuses it."""
    tup = algo_lib.Tuple.read(line)
    fldtype = algo_gen.Fldtype_Value(tup.get('fldtype')) if tup.get('fldtype') else 0
    nums = [_int(tup.get(k), -2**31, 2**31 - 1) for k in ('offset', 'width', 'aux')]
    ok = tup.head == 'gendb.msgfield' and fldtype is not None and None not in nums
    return Msgfield(tup.get('msgfield'), fldtype, tup.get('arg'), *nums) if ok else None


def openacr_msg_maybe(name, text):
    """Read the first row of the openacr layout TEXT, and return it with why it
    cannot lay out an app's message of ctype NAME, or with '' when it can
    (lib_x2prot::OpenacrMsgMaybe)."""
    msg = read_msg(get_openacr_first_row(text))
    why = ''
    if msg is None:
        why = "the layout's first row is no gendb.msg row"
    elif msg.ctype != name:
        why = "the layout's first row lays out %s, not %s" % (msg.ctype, name)
    elif msg.payloadhdr != 'ams.MsgHeader':
        why = '%s is framed by %s, and a body is framed by ams.MsgHeader' % (msg.ctype, msg.payloadhdr)
    elif msg.len < HDR_LEN:
        why = "%s is %d bytes, shorter than its own header" % (msg.ctype, msg.len)
    elif msg.type == 0 or msg.type >= x2db_gen.Appmsg_type_first:
        why = "%s has type %d, and an app's own type lies between 1 and %d, below the cluster's range" % (
            msg.ctype, msg.type, x2db_gen.Appmsg_type_first - 1)
    return msg, why


def openacr_field_maybe(msg, row):
    """Return why the field ROW of the openacr layout of MSG lies outside the
    message, or '' when it lies inside (lib_x2prot::OpenacrFieldMaybe).  A
    computed field (cppfunc) occupies no bytes, so it passes, and a read of it
    reads it as absent."""
    hdr, ln = HDR_LEN, msg.len
    if row.fldtype == algo_gen.Fldtype_cppfunc:
        return ''
    varlen = row.fldtype in (algo_gen.Fldtype_varlen, algo_gen.Fldtype_varlen2)
    endfld_ok = (row.width == 0 or (row.width >= hdr and row.width + 4 <= ln)) and \
        (row.fldtype != algo_gen.Fldtype_varlen2 or (row.aux >= hdr and row.aux + 4 <= ln))
    if varlen and (row.offset != ln or not endfld_ok):
        return '%s is a varlen at offset %d ended by fields at %d and %d, outside the %d fixed bytes of %s' % (
            row.msgfield, row.offset, row.width, row.aux, ln, msg.ctype)
    if not varlen and (row.offset < hdr or row.width < 0 or row.offset + row.width > ln):
        return '%s spans bytes %d to %d, outside bytes %d to %d of %s' % (
            row.msgfield, row.offset, row.offset + row.width, hdr, ln, msg.ctype)
    return ''


def openacr_field_fill(row, msgtype):
    """Return the field ROW of an app's message whose type number on the
    cluster is MSGTYPE as an x2_gen.Indexfld (lib_x2prot::OpenacrFieldFill)."""
    return x2_gen.Indexfld(msgfield=row.msgfield, msgtype=msgtype, fldtype=algo_gen.Fldtype(value=row.fldtype),
                           arg=row.arg, offset=row.offset, width=row.width, aux=row.aux)


def get_appmsg_key(typ):
    """Return the key on /sys/schema of the record that names the layout the
    office gave the type number TYP: appmsg/<type> in decimal
    (lib_x2prot::GetAppmsgKey)."""
    return 'appmsg/%d' % typ


def get_appmsg_schema_id(typ):
    """Return the id a reader files the /sys/schema record of the type number
    TYP under: the hash of the record's key under kind 0, which no stored
    schema has (lib_x2prot::GetAppmsgSchemaId)."""
    return get_schema_id(0, 'appmsg', get_appmsg_key(typ))


def decimal_id_maybe(key):
    """Return the id KEY names in decimal, or None when KEY is no such id:
    digits alone, no leading zero but in 0 itself, at most 2^64-1
    (lib_x2prot::DecimalIdMaybe)."""
    ok = 0 < len(key) <= 20 and (key[0] != '0' or len(key) == 1) and all('0' <= c <= '9' for c in key)
    return int(key) if ok and int(key) <= 2**64 - 1 else None


def appmsg_key_maybe(key):
    """Return the type number KEY, a key on /sys/schema, names as
    appmsg/<type>, or None when it names none (lib_x2prot::AppmsgKeyMaybe)."""
    tid = decimal_id_maybe(key[len('appmsg/'):]) if key.startswith('appmsg/') else None
    return tid if tid is not None and tid <= 0xffffffff else None


def read_appmsg_type(text):
    """Return the type number TEXT holds, an x2db.appmsg row's type as the C++
    code prints it: the name of an x2db.Appmsg type constant, or the number in
    decimal.  Return 0 for any other text."""
    v = x2db_gen.Appmsg_type_Value(text)
    if v is None:
        v = _int(text, 0, 0xffffffff) if text else None
    return v or 0


def _msg_len(msg):
    """The length of MSG as its header gives it, cut to the bytes MSG holds, or
    0 when MSG holds no header."""
    return min(_HDR.unpack_from(msg)[1], len(msg)) if len(msg) >= HDR_LEN else 0


def indexfld_int_q(fld):
    """Whether FLD reads an unsigned integer, which a dense index takes as an
    id (lib_x2prot::IndexfldIntQ)."""
    fixed = fld.fldtype.value in (algo_gen.Fldtype_fixed, algo_gen.Fldtype_fixed_be)
    return fixed and fld.arg in ('u8', 'u16', 'u32', 'u64') and 1 <= fld.width <= 8


def indexfld_bytes_q(fld):
    """Whether FLD reads a string of bytes, which a sparse index takes as a
    key: an inline array or string of char, a varlen of char or u8, or the
    computed field x2.SsimMsg/pkey (lib_x2prot::IndexfldBytesQ)."""
    t = fld.fldtype.value
    layout = t in (algo_gen.Fldtype_fixed, algo_gen.Fldtype_rpascal, algo_gen.Fldtype_rightpad,
                   algo_gen.Fldtype_leftpad, algo_gen.Fldtype_varlen, algo_gen.Fldtype_varlen2)
    computed = t == algo_gen.Fldtype_cppfunc and fld.msgfield == 'x2.SsimMsg/pkey'
    varlen = t in (algo_gen.Fldtype_varlen, algo_gen.Fldtype_varlen2)
    return (fld.arg == 'char' and layout) or (fld.arg == 'u8' and varlen) or computed


def indexfld_id_maybe(fld, msg):
    """Return the unsigned integer the field FLD holds in the message bytes
    MSG, or None when MSG is not of the field's type or the field reaches past
    it (lib_x2prot::IndexfldIdMaybe).  A fixed_be field reads big-endian, and
    every other one little-endian."""
    ok = len(msg) >= HDR_LEN and _HDR.unpack_from(msg)[0] == fld.msgtype and indexfld_int_q(fld) \
        and fld.offset >= 0 and fld.offset + fld.width <= _msg_len(msg)
    if not ok:
        return None
    at = bytes(msg[fld.offset:fld.offset + fld.width])
    return int.from_bytes(at, 'big' if fld.fldtype.value == algo_gen.Fldtype_fixed_be else 'little')


def _read_endfld(msg, off):
    """The u32 at byte OFF of MSG, or None when it reaches past the message."""
    return struct.unpack_from('<I', msg, off)[0] if off >= 0 and off + 4 <= _msg_len(msg) else None


def indexfld_key_maybe(fld, msg):
    """Return the bytes of the field FLD in the message bytes MSG, or None when
    MSG is not of the field's type or does not hold it
    (lib_x2prot::IndexfldKeyMaybe).  An unsigned integer field is its value as
    eight bytes, most significant first.  The computed field x2.SsimMsg/pkey is
    no field of an app's message, and reads as None."""
    n = _msg_len(msg)
    if n < HDR_LEN or _HDR.unpack_from(msg)[0] != fld.msgtype:
        return None
    if indexfld_int_q(fld):
        v = indexfld_id_maybe(fld, msg)
        return None if v is None else v.to_bytes(8, 'big')
    t = fld.fldtype.value
    beg, end = fld.offset, fld.offset + fld.width
    inside = beg >= 0 and fld.width >= 0 and end <= n
    ok = True
    if t == algo_gen.Fldtype_cppfunc:
        return None
    elif t in (algo_gen.Fldtype_varlen, algo_gen.Fldtype_varlen2):
        begoff = _read_endfld(msg, fld.width) if fld.width != 0 else 0
        endoff = _read_endfld(msg, fld.aux) if t == algo_gen.Fldtype_varlen2 else 0
        ok = begoff is not None and endoff is not None
        if ok:
            beg = fld.offset + begoff
            end = n if t == algo_gen.Fldtype_varlen else fld.offset + endoff
    elif t == algo_gen.Fldtype_rpascal:
        ok = fld.width > 0 and inside
        end = beg + min(msg[end - 1], fld.width - 1) if ok else beg
    elif t == algo_gen.Fldtype_rightpad:
        ok = inside
        while ok and end > beg and msg[end - 1] == (fld.aux & 0xff):
            end -= 1
    elif t == algo_gen.Fldtype_leftpad:
        ok = inside
        while ok and beg < end and msg[beg] == (fld.aux & 0xff):
            beg += 1
    else:
        # a fixed array of char reads to its first NUL
        ok = t == algo_gen.Fldtype_fixed and fld.arg == 'char' and inside
        if ok:
            nul = bytes(msg[beg:end]).find(b'\0')
            end = beg + nul if nul >= 0 else end
    ok = ok and 0 <= beg <= end <= n
    return bytes(msg[beg:end]) if ok else None

# the hex digits that algo::ParseHex1 reads, and those that KeyEncode writes
_HEX = b'0123456789abcdefABCDEF'
_HEXOUT = '0123456789ABCDEF'
# the largest code point, which takes the place of the byte 0xff of a C++ key
_MAX_CHAR = '\U0010ffff'
# the bounds of an i64 and of an i32, which C++ takes from stdint.h
INT64_MAX = (1 << 63) - 1
INT64_MIN = -(1 << 63)
INT32_MAX = (1 << 31) - 1
INT32_MIN = -(1 << 31)


def split_stream_spec(spec):
    """Split SPEC, "stream@range", and return (name, rng): the stream NAME
    before its first '@' and the range RNG after it.  When no '@' is present,
    NAME is SPEC and RNG is empty.  When '@' is the last character, NAME is
    everything before it and RNG is empty.  A caller should treat that bare '@'
    as malformed; this function only splits."""
    name, _, rng = spec.partition('@')
    return name, rng


def key_decode_maybe(text):
    """Decode TEXT, the text of a bracket in a key address, and return (ok, key,
    prefix).  OK is false when TEXT holds a malformed escape.  A key is bytes,
    and a bracket writes each byte as itself or as `%` and two hex digits, so
    `%5D` is a `]` and `%25` a `%`.  A `%` with nothing after it ends a prefix:
    it sets PREFIX and adds no byte.  A `%` followed by anything but two hex
    digits is malformed, and KEY holds the bytes decoded before it.  KEY is the
    bytes read as UTF-8.  A str from the command line holds each byte that is no
    part of a UTF-8 character as a surrogate escape, and the decode reads that
    byte back."""
    data = text.encode('utf-8', 'surrogateescape')
    ok = True
    prefix = False
    out = bytearray()
    i = 0
    while ok and i < len(data):
        c = data[i]
        escape = c == ord('%') and i + 2 < len(data) and data[i + 1] in _HEX and data[i + 2] in _HEX
        if c != ord('%'):
            out.append(c)
            i += 1
        elif i == len(data) - 1:
            prefix = True
            i += 1
        elif escape:
            out.append(int(data[i + 1:i + 3], 16))
            i += 3
        else:
            ok = False
    return ok, out.decode('utf-8', 'replace'), prefix


def key_encode(key):
    """Return KEY in the form a bracket of a key address holds it, the inverse
    of key_decode_maybe: `%`, `]` and every control character are written as `%`
    and two hex digits, and every other character as itself.  The C++ function
    appends the text to a string it is given."""
    out = ''
    for c in key:
        b = ord(c)
        if c == '%' or c == ']' or b < 0x20 or b == 0x7f:
            out += '%' + _HEXOUT[b >> 4] + _HEXOUT[b & 15]
        else:
            out += c
    return out


def key_prefix_end(prefix):
    """Return the first key past every key that starts with PREFIX, the end of
    the key range a prefix names, or an empty key, an open end, when no key
    follows them all.  Keys sort by their UTF-8 bytes, which is the order of
    their code points.  So the end is PREFIX with its trailing U+10FFFF dropped
    and its last code point raised by one, past the surrogates.  An empty
    prefix, or one of U+10FFFF alone, starts every key to the last."""
    n = len(prefix)
    while n > 0 and prefix[n - 1] == _MAX_CHAR:
        n -= 1
    ret = ''
    if n > 0:
        last = ord(prefix[n - 1]) + 1
        ret = prefix[:n - 1] + chr(0xe000 if last == 0xd800 else last)
    return ret


def key_range_prefix(lo, hi):
    """Return the longest prefix of LO that every key from LO up to HI, HI
    excluded, starts with: the key address that names every key of the range.
    An empty HI is an open end.  A prefix p covers the range when HI is at most
    key_prefix_end(p), the first key past every key p starts.  So the range a
    prefix read [p%] asks for gives p back, and a range of keys with nothing in
    common gives the empty prefix, every key of the index.  The prefix ends at a
    whole character, since a str holds no part of one."""
    n = len(lo)
    covered = False
    while not covered:
        end = key_prefix_end(lo[:n])
        covered = n == 0 or len(end) == 0 or (len(hi) > 0 and not end < hi)
        if not covered:
            n -= 1
    return lo[:n]


def split_key_addr(spec):
    """Split SPEC, a stream address, and return (ok, name, rng, keyspec): NAME,
    the path it names, RNG, the position range after its `@`, and KEYSPEC, an
    x2_gen.Keyspec, the keys it names.  OK is false when its key part is
    malformed.  The grammar is

        <path>[@<range>]
        <path>[@<range>][:<index>][<key>]
        <path>[@<range>][:<index>][<prefix>%]
        <path>[@<range>][:<index>][<beg>]..[<end>]
        <path>[@<range>][:<index>][<key>|<prefix>%]@<histrange>

    A path holds none of `@`, `:` and `[`, so the first of them ends it.  A
    range holds neither `:` nor `[`, so the first of those ends the range.  A
    range ahead of a key part comes back with the rest of the address, and every reader
    refuses it, since a key names no position.  A bracket runs to the
    first `]` after its `[` and holds one key, encoded (key_decode_maybe).  So
    it may hold `..`, `@` and `:` as they are, and a `]` or a `%` escaped.  A
    bracket ending in `%` names every key that starts with what stands before
    the `%`, and an empty bracket is the prefix of every key.  Around `..` the
    two brackets bound a range, an empty one an open end, and neither may be a
    prefix.  An @ after the key part names positions of each key's history, the
    way an @ after a path names positions of a stream.  So `s[k]@-10..` is the
    key's last ten values, and `s:index[5]@-10..` the last ten records of id 5.
    An address with no bracket names no keys, and an index named with no
    bracket is malformed."""
    end_path = len(spec)
    for i in range(len(spec) - 1, -1, -1):
        c = spec[i]
        if c == '@' or c == ':' or c == '[':
            end_path = i
    name = spec[:end_path]
    rng = ''
    keyspec = x2_gen.Keyspec()
    rest = spec[end_path:]
    ok = True
    if rest[:1] == '@':
        end_range = len(rest)
        for i in range(len(rest) - 1, 0, -1):
            if rest[i] == ':' or rest[i] == '[':
                end_range = i
        rng = rest[1:end_range]
        rest = rest[end_range:]
    if len(rest) > 0:
        if rest[:1] == ':':
            open_ = rest.find('[')
            ok = open_ > 1
            # an index with no bracket after it runs to the end
            keyspec.index = rest[1:open_] if open_ >= 0 else rest[1:]
            rest = rest[open_:] if ok else ''
        close = rest.find(']') if ok else -1
        ok = ok and rest[:1] == '[' and close > 0
        if ok:
            beg = rest[1:close]
            keyspec.keyed = True
            ok, keyspec.beg, keyspec.prefix = key_decode_maybe(beg)
            rest = rest[close + 1:]
            keyspec.range = rest.startswith('..')
            keyspec.hist = not keyspec.range and rest[:1] == '@'
            keyspec.histrange = rest[1:] if keyspec.hist else ''
            rest = rest[2:] if keyspec.range else '' if keyspec.hist else rest
            ok = ok and not (keyspec.range and keyspec.prefix)
            keyspec.prefix = keyspec.prefix or (len(beg) == 0 and not keyspec.range)
        if ok and len(rest) > 0:
            endprefix = False
            close = rest.find(']')
            ok = keyspec.range and rest[:1] == '[' and close == len(rest) - 1
            if ok:
                ok, keyspec.end, endprefix = key_decode_maybe(rest[1:close])
            ok = ok and not endprefix
    return ok, name, rng, keyspec


def plain_key_q(keyspec):
    """Whether KEYSPEC, as split_key_addr returns it, names one plain key,
    name[key]: no range, history, prefix or named index (x2read's PlainKeyQ)."""
    return bool(keyspec.keyed and not keyspec.range and not keyspec.hist and not keyspec.prefix
                and not keyspec.index)


def key_addr_str(path, keyspec):
    """Return the address of PATH followed by the key part KEYSPEC, an
    x2_gen.Keyspec, states: the inverse of split_key_addr.  Each key is encoded
    (key_encode), a prefix is closed by `%`, and the prefix of every key is
    written `[]`."""
    ret = path
    if len(keyspec.index) > 0:
        ret += ':' + keyspec.index
    if keyspec.keyed:
        ret += '['
        ret += key_encode(keyspec.beg)
        ret += '%]' if keyspec.prefix and len(keyspec.beg) > 0 else ']'
    if keyspec.range:
        ret += '..'
    if keyspec.range and len(keyspec.end) > 0:
        ret += '['
        ret += key_encode(keyspec.end)
        ret += ']'
    if keyspec.hist:
        ret += '@' + keyspec.histrange
    return ret


def make_key_addr(path, key, prefix, follow):
    """Return the address of the keys of the stream PATH named by KEY: every key
    that starts with KEY when PREFIX is set, and KEY alone when it is clear,
    with KEY encoded (key_addr_str).  With FOLLOW the address follows those keys
    (`@..`), and without it reads each one's newest record once."""
    keyspec = x2_gen.Keyspec()
    keyspec.keyed = True
    keyspec.beg = key
    keyspec.prefix = prefix
    keyspec.hist = follow
    keyspec.histrange = '..' if follow else ''
    return key_addr_str(path, keyspec)


def key_addr_range(keyspec):
    """Turn KEYSPEC, the x2_gen.Keyspec of a key address, into the key range a
    reader asks for, in place.  One key is a range whose two ends are that key.
    The committer reads it by the index's own rule, cut to the index's width or
    taken as an id; the reader does not know which the index takes.  A prefix
    is the range from the prefix to the first key past every key it starts
    (key_prefix_end), so the empty prefix is the open range of every key the
    index holds.  A key's history stays a read of that one key."""
    point = keyspec.keyed and not keyspec.range and not keyspec.hist and not keyspec.prefix
    prefix = keyspec.keyed and not keyspec.hist and keyspec.prefix
    if point:
        keyspec.end = keyspec.beg
    if prefix:
        keyspec.end = key_prefix_end(keyspec.beg)
        keyspec.prefix = False
    keyspec.range = keyspec.keyed and not keyspec.hist


def _read_decimal_maybe(text, max_):
    """Read TEXT, a decimal number, and return (ok, value): whether TEXT holds
    one whose value is at most MAX_, and that value.  TEXT holds digits alone,
    so an empty text, a sign, a space, a hex form or any character after the
    digits makes it malformed, and so does a value past MAX_.  A range names a
    position in decimal, and a reader that took `1x` as 1 or `1..2..3` as 1..2
    would read a range nobody wrote."""
    ok = len(text) > 0
    out = 0
    i = 0
    while ok and i < len(text):
        c = text[i]
        digit = ord(c) - ord('0')
        ok = '0' <= c <= '9' and out <= (max_ - digit) // 10
        if ok:
            out = out * 10 + digit
        i += 1
    return ok, out


def _add_clamp(a, b):
    """Return A plus B, held at INT64_MAX or INT64_MIN where the sum would pass
    it.  A position near either end of the i64 range, `inf` taken as one
    message or a base of INT64_MAX with an offset, then resolves to the end it
    reached."""
    ret = 0
    if b > 0 and a > INT64_MAX - b:
        ret = INT64_MAX
    elif b < 0 and a < INT64_MIN - b:
        ret = INT64_MIN
    else:
        ret = a + b
    return ret


def seqexpr_parse_str(text):
    """Parse TEXT, one endpoint of a position range, and return (ok, seqexpr):
    whether TEXT is one, and the x2_gen.Seqexpr it names.  The forms are

        <integer>                    absolute, base=N, off=0
        -<integer>                   eof-relative shorthand: symbol=eof, off=-N
        eof | inf                    symbol=eof/inf, base=0, off=0
        eof('+'|'-')<integer>        symbol=eof, off=+/-N
        inf('+'|'-')<integer>        refused: inf takes no offset
        <integer>('+'|'-')<integer>  symbol=abs, base=N, off=+/-M

    An <integer> is decimal digits alone (_read_decimal_maybe).  A base reaches
    INT64_MAX and an offset the range of an i32, so `eof-2147483648` reads and
    `eof+2147483648` is refused.  At most one '+' or '-' follows the optional
    leading '-' of the eof shorthand.  OK is false when TEXT is empty, holds a
    character past a number, holds a number past its range, or takes any other
    form."""
    out = x2_gen.Seqexpr()
    ok = len(text) > 0
    out.symbol = x2_gen.Seqexpr_symbol_abs
    out.base = 0
    out.off = 0
    leading_neg = ok and text[0] == '-'
    if leading_neg:
        ok, n = _read_decimal_maybe(text[1:], -INT32_MIN)
        if ok:
            out.symbol = x2_gen.Seqexpr_symbol_eof
            out.off = -n
    else:
        # The operator splits <prefix> [ ('+'|'-') <offset> ].  It is the first
        # '+' or '-' past position 0, so a leading sign does not count.
        op = -1
        for i in range(1, len(text)):
            if text[i] == '+' or text[i] == '-':
                op = i
                break
        prefix = text[:op] if op >= 0 else text
        offstr = text[op + 1:] if op >= 0 else ''
        if prefix == 'eof':
            out.symbol = x2_gen.Seqexpr_symbol_eof
        elif prefix == 'inf':
            out.symbol = x2_gen.Seqexpr_symbol_inf
        else:
            n = 0
            if ok:
                ok, n = _read_decimal_maybe(prefix, INT64_MAX)
            if ok:
                out.symbol = x2_gen.Seqexpr_symbol_abs
                out.base = n
        # apply the offset if one was found
        if ok and op >= 0:
            neg = text[op] == '-'
            ok, off_n = _read_decimal_maybe(offstr, -INT32_MIN if neg else INT32_MAX)
            ok = ok and out.symbol != x2_gen.Seqexpr_symbol_inf
            if ok:
                out.off = -off_n if neg else off_n
    return ok, out


def msgrange_parse_str(text):
    """Parse a position range from TEXT, and return (ok, msgrange): whether
    TEXT is one, and the x2_gen.Msgrange it names.  The grammar, which
    txt/exe/x2read/README.md documents for the reader, is

        ""              -> whole stream, [open, eof)
        <seq>           -> single message @seq
        <seq>..         -> [seq, inf), follow
        ..<seq>         -> [open, seq)
        <seq>..<seq>    -> [a, b)

    A range that states no left endpoint leaves it at the `open` symbol.  That
    symbol resolves to the position the open answered with: zero for an ordinary
    open, the checkpoint's position for a reference open.  The single-dash form
    `A-B` is no range: it parses as one endpoint with a negative offset, so
    `A-B` names the one message at A-B, and never the interval [A,B)."""
    out = x2_gen.Msgrange()
    out.beg.symbol = x2_gen.Seqexpr_symbol_open
    out.beg.base = 0
    out.beg.off = 0
    out.end.symbol = x2_gen.Seqexpr_symbol_abs
    out.end.base = 0
    out.end.off = 0
    out.follow = False
    out.single = False
    ok = True
    if len(text) == 0:
        # the empty range is [open, eof): leave the defaults, and set end to eof
        out.end.symbol = x2_gen.Seqexpr_symbol_eof
    else:
        sep = text.find('..')
        if sep < 0:
            # one message
            ok, out.beg = seqexpr_parse_str(text)
            out.single = ok
        else:
            left = text[:sep]
            right = text[sep + 2:]
            if len(left) > 0:
                ok, out.beg = seqexpr_parse_str(left)
            # An empty right endpoint is an open end, which follows.  "inf" is
            # an open end too, kept so that a -end:inf command line still reads.
            if not ok:
                pass
            elif len(right) == 0:
                out.follow = True
                out.end.symbol = x2_gen.Seqexpr_symbol_inf
            else:
                ok, out.end = seqexpr_parse_str(right)
                out.follow = ok and out.end.symbol == x2_gen.Seqexpr_symbol_inf
    return ok, out


def _resolve_seqexpr(e, current_eof, open_beg):
    """Return the position that the x2_gen.Seqexpr E names against CURRENT_EOF
    and OPEN_BEG: inf is INT64_MAX, eof+/-off is current_eof + off, and
    open+/-off is open_beg + off, each sum held inside the i64 range
    (_add_clamp).  The floor of 0 is msgrange_resolve's job, since it depends on
    which endpoint E is."""
    ret = 0
    if e.symbol == x2_gen.Seqexpr_symbol_abs:
        ret = _add_clamp(e.base, e.off)
    elif e.symbol == x2_gen.Seqexpr_symbol_eof:
        ret = _add_clamp(current_eof, e.off)
    elif e.symbol == x2_gen.Seqexpr_symbol_open:
        ret = _add_clamp(open_beg, e.off)
    else:
        ret = INT64_MAX
    return ret


def msgrange_resolve(r, current_eof, open_beg):
    """Resolve the symbolic endpoints of R, an x2_gen.Msgrange, to absolute
    positions, and return (beg_seq, end_seq).  CURRENT_EOF is the stream's
    current end, and OPEN_BEG the position that the open that matched this
    stream says to start at.

    OPEN_BEG makes a resume work through the same range grammar that every other
    read uses.  A reader that names a group's reference (`/cut/x/cut^`) states
    no left endpoint of its own, because the checkpoint states it, and the
    open-ack carries the component's position per stream.  So an unstated left
    endpoint resolves to OPEN_BEG.  An ordinary open says nothing about a
    position and answers zero, so it resolves the endpoint to the beginning of
    the stream.

    A negative position is clamped to 0.  For one message, end_seq is
    beg_seq + 1, held at INT64_MAX.  For a range that follows, end_seq is
    INT64_MAX, so the caller knows that it has no upper bound."""
    beg_seq = _resolve_seqexpr(r.beg, current_eof, open_beg)
    if beg_seq < 0:
        beg_seq = 0
    if r.single:
        end_seq = _add_clamp(beg_seq, 1)
    elif r.follow:
        end_seq = INT64_MAX
    else:
        end_seq = _resolve_seqexpr(r.end, current_eof, open_beg)
        if end_seq < 0:
            end_seq = 0
    return beg_seq, end_seq


def key_follow_q(keyspec):
    """True when KEYSPEC, an x2_gen.Keyspec, follows its key or prefix: its
    window after the key part is `..`, open at both ends, as in `s[k]@..` and
    `s[p%]@..`.  A follow reads each key's newest value and then each newer
    value as it lands, and never ends.  Every other window reads the key's
    history once: `s[k]@-10..` its last ten values, `s[k]@..eof` every value it
    holds."""
    ret = False
    if keyspec.hist:
        ok, r = msgrange_parse_str(keyspec.histrange)
        ret = ok and r.follow and r.beg.symbol == x2_gen.Seqexpr_symbol_open
    return ret


def key_hist_window_maybe(rng):
    """Return (ok, lastn, start, end): the window of a key's history that RNG
    names, in the form an index-record read takes it, and whether RNG names one.
    The window is the newest LASTN entries, or the whole history when it is 0,
    from index seq START on and before END, or to the end when END is 0.  An
    empty RNG is every value.  `N` is the one at N, `N..M` those from N up to M,
    `..M` those before M, `-N..` and `eof-N..` the newest N, and `eof-1` the
    newest.  A range whose end the history's own eof decides elsewhere, such as
    `eof-5..eof-2`, needs the eof that the reader does not have, and OK is
    false.  So it is for one that follows the history past its end.  A window
    `N..M` whose end is at or before its start names nothing, and OK is false too: an
    end of 0 would otherwise read as the open end it means on the wire, so
    `@..0` would read every value."""
    r = x2_gen.Msgrange()
    ok = len(rng) == 0
    if not ok:
        ok, r = msgrange_parse_str(rng)
    beg_abs = r.beg.symbol == x2_gen.Seqexpr_symbol_abs
    beg_eof = r.beg.symbol == x2_gen.Seqexpr_symbol_eof
    beg_open = r.beg.symbol == x2_gen.Seqexpr_symbol_open
    end_abs = r.end.symbol == x2_gen.Seqexpr_symbol_abs
    end_open = r.end.symbol == x2_gen.Seqexpr_symbol_inf or (
        r.end.symbol == x2_gen.Seqexpr_symbol_eof and r.end.off == 0)
    beg_abs_seq = max(0, _add_clamp(r.beg.base, r.beg.off))
    lastn = 0
    start = 0
    end = 0
    if not ok or len(rng) == 0:
        # malformed, or every value
        pass
    elif r.single and beg_abs:
        start = beg_abs_seq
        end = _add_clamp(beg_abs_seq, 1)
    elif r.single and beg_eof:
        ok = r.beg.off == -1
        lastn = 1 if ok else 0
    elif r.single:
        ok = False
    elif beg_eof:
        ok = r.beg.off < 0 and end_open
        lastn = -r.beg.off if ok else 0
    elif beg_abs or beg_open:
        start = beg_abs_seq if beg_abs else 0
        end = max(0, _add_clamp(r.end.base, r.end.off)) if end_abs else 0
        ok = end_open or (end_abs and end > start)
    else:
        ok = False
    return ok, lastn, start, end
