// Copyright (C) 2026 AlgoX2 Corp
//
// License: Apache
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Target: jlib_x2cli (custom) -- The Java client of X2: the x2cli library, its loop, its tools and its tests
// Source: java/port/lib_x2prot.java
//

package port;

import gen.algo;
import gen.x2;
import gen.x2db;

import java.io.ByteArrayOutputStream;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Arrays;

// The rules of the C++ lib_x2prot that the Java client shares, under the C++
// names: the id of a payload schema; the rows of an app's openacr layout; and
// the reads of a field out of a message.  A layout comes from a client, so
// every offset and width a layout gives comes off the wire, and a read refuses
// a field that reaches past its message.  Beside them it holds the stream
// address: its split, its position range and its key part.  The class holds no
// socket, clock or thread, so the x2cli library may use it.  The codecs of the
// C++ namespace lib_x2prot are the generated class gen.lib_x2prot.
public final class lib_x2prot {
    private lib_x2prot() {
    }

    // The length of ams.MsgHeader, the header that frames every message.
    public static final int HDR_LEN = 8;

    // The SHA-256 digest of DATA, as OpenSSL's SHA256 computes it for
    // lib_x2prot::GetSchemaId.
    public static byte[] sha256(byte[] data) {
        try {
            return MessageDigest.getInstance("SHA-256").digest(data);
        } catch (NoSuchAlgorithmException e) {
            // every Java runtime carries SHA-256
            throw new IllegalStateException(e);
        }
    }

    // The id of the schema of x2.Schemakind value KIND, message name NAME and
    // text TEXT (lib_x2prot::GetSchemaId): the first 128 bits of SHA-256 over
    // the kind's byte, the name, one zero byte and the text.
    public static byte[] getSchemaId(int kind, String name, String text) {
        byte[] n = name.getBytes(StandardCharsets.UTF_8);
        byte[] t = text.getBytes(StandardCharsets.UTF_8);
        byte[] buf = new byte[2 + n.length + t.length];
        buf[0] = (byte)kind;
        System.arraycopy(n, 0, buf, 1, n.length);
        System.arraycopy(t, 0, buf, 2 + n.length, t.length);
        return Arrays.copyOf(sha256(buf), 16);
    }

    // The 16 bytes ID of a schema id as x2.SchemaId prints them, the key
    // /sys/schema stores the schema under.
    public static String schemaIdText(byte[] id) {
        return algo_lib.uuid(id);
    }

    // The first row of the openacr layout TEXT, its gendb.msg row
    // (lib_x2prot::GetOpenacrFirstRow).
    public static String getOpenacrFirstRow(String text) {
        int i = text.indexOf('\n');
        return i >= 0 ? text.substring(0, i) : text;
    }

    // The gendb.msg row of an openacr layout.
    public static final class Msg {
        public String ctype = "";
        public String payloadhdr = "";
        public long type;
        public long len;
    }

    // One gendb.msgfield row of an openacr layout.
    public static final class Msgfield {
        public String msgfield = "";
        public int fldtype;
        public String arg = "";
        public int offset;
        public int width;
        public int aux;

        // The ctype of the field, its key up to the last slash
        // (gendb.Msgfield.msg).
        public String msg() {
            int i = msgfield.lastIndexOf('/');
            return i >= 0 ? msgfield.substring(0, i) : "";
        }

        // The name of the field, its key after the last slash
        // (gendb.Msgfield.name).
        public String name() {
            return msgfield.substring(msgfield.lastIndexOf('/') + 1);
        }
    }

    // The decimal number TEXT holds, with a minus allowed when SIGNED and in
    // the range of an i32, or of a u32 otherwise; 0 for an empty TEXT, and
    // null for any other text.
    private static Long readNum(String text, boolean signed) {
        Long ret = null;
        if (text.isEmpty()) {
            ret = 0L;
        } else if (text.matches(signed ? "-?[0-9]{1,10}" : "[0-9]{1,10}")) {
            long v = Long.parseLong(text);
            boolean ok = signed ? v >= Integer.MIN_VALUE && v <= Integer.MAX_VALUE : v <= 0xffffffffL;
            ret = ok ? v : null;
        }
        return ret;
    }

    // The gendb.msg row LINE holds, or null when LINE holds no such row or a
    // type or length that does not read (gendb::Msg_ReadStrptrMaybe).
    public static Msg readMsg(String line) {
        algo_lib.Tuple tup = algo_lib.readTuple(line);
        Long type = readNum(tup.get("type"), false);
        Long len = readNum(tup.get("len"), true);
        Msg ret = null;
        if (tup.head.equals("gendb.msg") && type != null && len != null) {
            ret = new Msg();
            ret.ctype = tup.get("ctype");
            ret.payloadhdr = tup.get("payloadhdr");
            ret.type = type;
            ret.len = len;
        }
        return ret;
    }

    // The gendb.msgfield row LINE holds, or null when LINE holds no such row,
    // or a layout name, offset, width or aux that does not read
    // (gendb::Msgfield_ReadStrptrMaybe).
    public static Msgfield readMsgfield(String line) {
        algo_lib.Tuple tup = algo_lib.readTuple(line);
        String name = tup.get("fldtype");
        Integer fldtype = name.isEmpty() ? Integer.valueOf(0) : algo.Fldtype.value(name);
        Long offset = readNum(tup.get("offset"), true);
        Long width = readNum(tup.get("width"), true);
        Long aux = readNum(tup.get("aux"), true);
        Msgfield ret = null;
        if (tup.head.equals("gendb.msgfield") && fldtype != null && offset != null && width != null && aux != null) {
            ret = new Msgfield();
            ret.msgfield = tup.get("msgfield");
            ret.fldtype = fldtype;
            ret.arg = tup.get("arg");
            ret.offset = (int)(long)offset;
            ret.width = (int)(long)width;
            ret.aux = (int)(long)aux;
        }
        return ret;
    }

    // Why the openacr layout TEXT can not lay out an app's message of ctype
    // NAME, or "" when it can (lib_x2prot::OpenacrMsgMaybe).  MSG[0] receives
    // the layout's first row, or null when the row does not read.
    public static String openacrMsgMaybe(String name, String text, Msg[] msg) {
        Msg m = readMsg(getOpenacrFirstRow(text));
        String why = "";
        if (m == null) {
            why = "the layout's first row is no gendb.msg row";
        } else if (!m.ctype.equals(name)) {
            why = "the layout's first row lays out " + m.ctype + ", not " + name;
        } else if (!m.payloadhdr.equals("ams.MsgHeader")) {
            why = m.ctype + " is framed by " + m.payloadhdr + ", and a body is framed by ams.MsgHeader";
        } else if (m.len < HDR_LEN) {
            why = m.ctype + " is " + m.len + " bytes, shorter than its own header";
        } else if (m.type == 0 || m.type >= x2db.Appmsg.type_first) {
            why = m.ctype + " has type " + m.type + ", and an app's own type lies between 1 and " + (x2db.Appmsg.type_first - 1)
                + ", below the cluster's range";
        }
        msg[0] = m;
        return why;
    }

    // Why the field ROW of the openacr layout of MSG lies outside the message,
    // or "" when it lies inside (lib_x2prot::OpenacrFieldMaybe).  A computed
    // field (cppfunc) occupies no bytes, so it passes, and a reader reads it
    // as absent.
    public static String openacrFieldMaybe(Msg msg, Msgfield row) {
        long hdr = HDR_LEN;
        long len = msg.len;
        boolean varlen = row.fldtype == algo.Fldtype.varlen || row.fldtype == algo.Fldtype.varlen2;
        boolean computed = row.fldtype == algo.Fldtype.cppfunc;
        boolean endfldOk = (row.width == 0 || row.width >= hdr && row.width + 4L <= len)
            && (row.fldtype != algo.Fldtype.varlen2 || row.aux >= hdr && row.aux + 4L <= len);
        String ret = "";
        if (computed) {
            // no bytes to place
        } else if (varlen && (row.offset != len || !endfldOk)) {
            ret = row.msgfield + " is a varlen at offset " + row.offset + " ended by fields at " + row.width + " and " + row.aux
                + ", outside the " + len + " fixed bytes of " + msg.ctype;
        } else if (!varlen && (row.offset < hdr || row.width < 0 || (long)row.offset + row.width > len)) {
            ret = row.msgfield + " spans bytes " + row.offset + " to " + ((long)row.offset + row.width) + ", outside bytes " + hdr
                + " to " + len + " of " + msg.ctype;
        }
        return ret;
    }

    // Why the openacr layout TEXT can not lay out an app's message of ctype
    // NAME, or "" when it can (lib_x2prot::OpenacrLayoutMaybe): its gendb.msg
    // row frames the message by ams.MsgHeader (openacrMsgMaybe), every later
    // row is a gendb.msgfield row of that ctype, and every field lies inside
    // the message (openacrFieldMaybe).  MSG[0] receives the layout's first
    // row, as for openacrMsgMaybe.
    public static String openacrLayoutMaybe(String name, String text, Msg[] msg) {
        String ret = openacrMsgMaybe(name, text, msg);
        String[] lines = text.split("\n", -1);
        for (int i = 1; ret.isEmpty() && i < lines.length; i++) {
            Msgfield row = lines[i].isEmpty() ? null : readMsgfield(lines[i]);
            if (lines[i].isEmpty()) {
                // the text ends with a newline
            } else if (row == null) {
                ret = "a row after the first is no gendb.msgfield row";
            } else if (!row.msg().equals(msg[0].ctype)) {
                ret = "the row of " + row.msgfield + " lays out another ctype than " + msg[0].ctype;
            } else {
                ret = openacrFieldMaybe(msg[0], row);
            }
        }
        return ret;
    }

    // The index field that reads ROW out of the messages of the cluster's type
    // number MSGTYPE (lib_x2prot::OpenacrFieldFill).
    public static x2.Indexfld openacrFieldFill(Msgfield row, long msgtype) {
        x2.Indexfld ret = new x2.Indexfld();
        ret.msgfield = row.msgfield;
        ret.msgtype = msgtype;
        ret.fldtype.value = row.fldtype;
        ret.arg = row.arg;
        ret.offset = row.offset;
        ret.width = row.width;
        ret.aux = row.aux;
        return ret;
    }

    // The key on /sys/schema of the record of the type number TYP:
    // appmsg/<type> (lib_x2prot::GetAppmsgKey).
    public static String getAppmsgKey(long typ) {
        return "appmsg/" + typ;
    }

    // The id a reader files the /sys/schema record of the type number TYP
    // under (lib_x2prot::GetAppmsgSchemaId).
    public static byte[] getAppmsgSchemaId(long typ) {
        return getSchemaId(0, "appmsg", getAppmsgKey(typ));
    }

    // The id KEY names in decimal, or null (lib_x2prot::DecimalIdMaybe).  An
    // id above 2^63-1 keeps its bits in the long.
    public static Long decimalIdMaybe(String key) {
        boolean ok = key.matches("[0-9]{1,20}") && (key.charAt(0) != '0' || key.length() == 1);
        Long ret = null;
        if (ok) {
            try {
                ret = Long.parseUnsignedLong(key);
            } catch (NumberFormatException e) {
                ret = null;
            }
        }
        return ret;
    }

    // The type number KEY names as appmsg/<type>, or null
    // (lib_x2prot::AppmsgKeyMaybe).
    public static Long appmsgKeyMaybe(String key) {
        Long v = key.startsWith("appmsg/") ? decimalIdMaybe(key.substring("appmsg/".length())) : null;
        return v != null && v >= 0 && v <= 0xffffffffL ? v : null;
    }

    // The type number TEXT holds, an x2db.appmsg row's type as the C++ code
    // prints it: the name of an x2db.Appmsg type constant, or the number in
    // decimal; 0 for any other text.
    public static long readAppmsgType(String text) {
        Long named = x2db.Appmsg.type_value(text);
        Long v = named != null ? named : text.matches("[0-9]{1,10}") ? Long.valueOf(text) : null;
        return v != null && v <= 0xffffffffL ? v : 0;
    }

    // The u32 at byte OFF of BUF, little-endian.
    public static long u32(byte[] buf, int off) {
        return (buf[off] & 0xffL) | (buf[off + 1] & 0xffL) << 8 | (buf[off + 2] & 0xffL) << 16 | (buf[off + 3] & 0xffL) << 24;
    }

    // The length of MSG as its header gives it, cut to the bytes MSG holds.
    private static int msgLen(byte[] msg) {
        return msg.length < HDR_LEN ? 0 : (int)Math.min(u32(msg, 4), msg.length);
    }

    // The type of MSG, or -1 when it holds no header.
    private static long msgType(byte[] msg) {
        return msg.length < HDR_LEN ? -1 : u32(msg, 0);
    }

    // Whether FLD reads an unsigned integer (lib_x2prot::IndexfldIntQ).
    public static boolean indexfldIntQ(x2.Indexfld fld) {
        int t = fld.fldtype.value;
        boolean fixed = t == algo.Fldtype.fixed || t == algo.Fldtype.fixed_be;
        boolean arg = fld.arg.equals("u8") || fld.arg.equals("u16") || fld.arg.equals("u32") || fld.arg.equals("u64");
        return fixed && arg && fld.width >= 1 && fld.width <= 8;
    }

    // Whether FLD reads a string of bytes (lib_x2prot::IndexfldBytesQ).
    public static boolean indexfldBytesQ(x2.Indexfld fld) {
        int t = fld.fldtype.value;
        boolean layout = t == algo.Fldtype.fixed || t == algo.Fldtype.rpascal || t == algo.Fldtype.rightpad
            || t == algo.Fldtype.leftpad || t == algo.Fldtype.varlen || t == algo.Fldtype.varlen2;
        boolean computed = t == algo.Fldtype.cppfunc && fld.msgfield.equals("x2.SsimMsg/pkey");
        boolean varlen = t == algo.Fldtype.varlen || t == algo.Fldtype.varlen2;
        return fld.arg.equals("char") && layout || fld.arg.equals("u8") && varlen || computed;
    }

    // The unsigned integer the field FLD holds in the message bytes MSG, or
    // null when MSG is not of the field's type or the field reaches past it
    // (lib_x2prot::IndexfldIdMaybe).  A u64 above 2^63-1 keeps its bits.
    public static Long indexfldIdMaybe(x2.Indexfld fld, byte[] msg) {
        boolean ok = msgType(msg) == fld.msgtype && indexfldIntQ(fld) && fld.offset >= 0
            && (long)fld.offset + fld.width <= msgLen(msg);
        Long ret = null;
        if (ok) {
            long v = 0;
            boolean be = fld.fldtype.value == algo.Fldtype.fixed_be;
            for (int i = 0; i < fld.width; i++) {
                long b = msg[fld.offset + i] & 0xffL;
                v = be ? v << 8 | b : v | b << (8 * i);
            }
            ret = v;
        }
        return ret;
    }

    // The u32 at byte OFF of MSG, or -1 when it reaches past the message.
    private static long readEndfld(byte[] msg, int off) {
        return off >= 0 && (long)off + 4 <= msgLen(msg) ? u32(msg, off) : -1;
    }

    // The bytes of the field FLD in the message bytes MSG, or null when MSG is
    // not of the field's type or does not hold it
    // (lib_x2prot::IndexfldKeyMaybe).  An unsigned integer field is its value
    // as eight bytes, most significant first.  The computed field
    // x2.SsimMsg/pkey is no field of an app's message.
    public static byte[] indexfldKeyMaybe(x2.Indexfld fld, byte[] msg) {
        int n = msgLen(msg);
        byte[] ret = null;
        if (n >= HDR_LEN && msgType(msg) == fld.msgtype && indexfldIntQ(fld)) {
            Long v = indexfldIdMaybe(fld, msg);
            if (v != null) {
                ret = new byte[8];
                for (int i = 0; i < 8; i++) {
                    ret[i] = (byte)(v >>> (8 * (7 - i)));
                }
            }
        } else if (n >= HDR_LEN && msgType(msg) == fld.msgtype) {
            int t = fld.fldtype.value;
            long beg = fld.offset;
            long end = (long)fld.offset + fld.width;
            boolean inside = beg >= 0 && fld.width >= 0 && end <= n;
            boolean ok = true;
            if (t == algo.Fldtype.cppfunc) {
                ok = false;
            } else if (t == algo.Fldtype.varlen || t == algo.Fldtype.varlen2) {
                long begoff = fld.width != 0 ? readEndfld(msg, fld.width) : 0;
                long endoff = t == algo.Fldtype.varlen2 ? readEndfld(msg, fld.aux) : 0;
                ok = begoff >= 0 && endoff >= 0;
                if (ok) {
                    beg = fld.offset + begoff;
                    end = t == algo.Fldtype.varlen ? n : fld.offset + endoff;
                }
            } else if (t == algo.Fldtype.rpascal) {
                ok = fld.width > 0 && inside;
                end = ok ? beg + Math.min(msg[(int)end - 1] & 0xff, fld.width - 1) : beg;
            } else if (t == algo.Fldtype.rightpad) {
                ok = inside;
                while (ok && end > beg && (msg[(int)end - 1] & 0xff) == (fld.aux & 0xff)) {
                    end--;
                }
            } else if (t == algo.Fldtype.leftpad) {
                ok = inside;
                while (ok && beg < end && (msg[(int)beg] & 0xff) == (fld.aux & 0xff)) {
                    beg++;
                }
            } else {
                // a fixed array of char reads to its first NUL
                ok = t == algo.Fldtype.fixed && fld.arg.equals("char") && inside;
                for (long i = beg; ok && i < end; i++) {
                    if (msg[(int)i] == 0) {
                        end = i;
                    }
                }
            }
            ok = ok && beg >= 0 && beg <= end && end <= n;
            ret = ok ? Arrays.copyOfRange(msg, (int)beg, (int)end) : null;
        }
        return ret;
    }

    // The port of cpp/lib_x2prot/msgrange.cpp: the parser, resolver and splitter
    // of a stream address, `<path>[@<range>][:<index>][<key>]...`.  Each
    // function translates the C++ function of the same name, in the same order, on
    // the generated x2.Keyspec, x2.Seqexpr and x2.Msgrange.  Grammar in
    // txt/exe/x2read/README.md.
    //
    // A C++ function that fills out parameters returns a record here.  The record
    // holds ok first, when the C++ function returns a bool, and then
    // each out parameter under its C++ name.  It holds every partial result even
    // when ok is false, as the C++ out parameters do.  A parameter that the C++
    // function reads and changes, such as KeyEncode's OUT, stays a parameter.
    //
    // C++ holds a key as bytes, and the generated x2.Keyspec holds it as a String,
    // so a key here is the String of its UTF-8 text.  An escape in a bracket
    // decodes to a byte, and the bytes of a bracket are read as UTF-8.  A byte that
    // is no part of a UTF-8 character decodes to U+FFFD.  keyEncode writes each
    // character as its UTF-8 bytes, and escapes `%`, `]` and every control
    // character.  Keys sort by their UTF-8 bytes, which is the order of their code
    // points.  So keyPrefixEnd raises the last code point, past the surrogates,
    // and drops trailing U+10FFFF where the C++ code drops trailing 0xff bytes.
    // keyRangePrefix compares and cuts keys by code point.


    // The two parts of a stream spec: NAME, the stream, and RANGE, the text
    // after its first `@`.
    public record StreamSpec(String name, String range) {
    }

    // Split "stream@range" into NAME and RANGE.  When no '@' is present,
    // NAME = INPUT and RANGE is empty.  When '@' is the last character,
    // NAME = everything before and RANGE = empty -- callers should treat
    // a bare '@' as malformed; this function just splits.
    public static StreamSpec splitStreamSpec(String input) {
        int at = input.indexOf('@');
        String name = at < 0 ? input : input.substring(0, at);
        String range = at < 0 ? "" : input.substring(at + 1);
        return new StreamSpec(name, range);
    }

    // What keyDecodeMaybe read: OK is false for a malformed escape, OUT is the
    // key decoded up to the end or up to that escape, and PREFIX says the text
    // ended in a `%`.
    public record DecodedKey(boolean ok, String out, boolean prefix) {
    }

    // Decode IN, the text of a bracket in a key address, into OUT, and return
    // ok false when it holds a malformed escape.  A key is bytes, and a bracket
    // writes each byte as itself or as `%` and two hex digits, so `%5D` is a `]`
    // and `%25` a `%`.  A `%` with nothing after it ends a prefix: it sets PREFIX
    // and adds no byte.  A `%` followed by anything but two hex digits is
    // malformed.  The loop walks the UTF-8 bytes of IN, and the key is the bytes
    // it wrote, read as UTF-8.
    public static DecodedKey keyDecodeMaybe(String in) {
        byte[] text = in.getBytes(StandardCharsets.UTF_8);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        boolean ok = true;
        boolean prefix = false;
        int i = 0;
        while (ok && i < text.length) {
            byte c = text[i];
            int hi = i + 2 < text.length ? Character.digit(text[i + 1], 16) : -1;
            int lo = i + 2 < text.length ? Character.digit(text[i + 2], 16) : -1;
            boolean escape = c == '%' && hi >= 0 && lo >= 0;
            if (c != '%') {
                out.write(c);
                i++;
            } else if (i == text.length - 1) {
                prefix = true;
                i++;
            } else if (escape) {
                out.write(hi * 16 + lo);
                i += 3;
            } else {
                ok = false;
            }
        }
        return new DecodedKey(ok, out.toString(StandardCharsets.UTF_8), prefix);
    }

    // Append KEY to OUT in the form a bracket of a key address holds it, the
    // inverse of keyDecodeMaybe: `%`, `]` and every control character are
    // written as `%` and two hex digits, and every other character as itself.
    // Each escaped character is one byte of UTF-8, since every byte of a longer
    // character is 0x80 or more.
    public static void keyEncode(String key, StringBuilder out) {
        for (int c : key.codePoints().toArray()) {
            if (c == '%' || c == ']' || c < 0x20 || c == 0x7f) {
                out.append('%');
                out.append("0123456789ABCDEF".charAt(c >> 4));
                out.append("0123456789ABCDEF".charAt(c & 15));
            } else {
                out.appendCodePoint(c);
            }
        }
    }

    // Return the first key past every key that starts with PREFIX, the end of
    // the key range a prefix names, or an empty key, an open end, when no key
    // follows them all.  Keys sort by their code points, so the end is PREFIX
    // with its trailing U+10FFFF dropped and its last code point raised by one,
    // past the surrogates.  An empty prefix, or one of U+10FFFF alone, starts
    // every key to the last.
    public static String keyPrefixEnd(String prefix) {
        int[] cp = prefix.codePoints().toArray();
        int n = cp.length;
        while (n > 0 && cp[n - 1] == Character.MAX_CODE_POINT) {
            n--;
        }
        StringBuilder ret = new StringBuilder();
        if (n > 0) {
            int last = cp[n - 1] + 1;
            ret.append(new String(cp, 0, n - 1));
            ret.appendCodePoint(last == Character.MIN_SURROGATE ? Character.MAX_SURROGATE + 1 : last);
        }
        return ret.toString();
    }

    // Return the longest prefix of LO that every key from LO up to HI, HI
    // excluded, starts with: the key address that names every key of the range.
    // An empty HI is an open end.  A prefix p covers the range when HI is at
    // most keyPrefixEnd(p), the first key past every key p starts, so the range
    // a prefix read [p%] asks for gives p back, and a range of keys with nothing
    // in common gives the empty prefix, every key of the index.  Keys compare by
    // code point, the order of their UTF-8 bytes.
    public static String keyRangePrefix(String lo, String hi) {
        int[] cp = lo.codePoints().toArray();
        int[] hicp = hi.codePoints().toArray();
        int n = cp.length;
        boolean covered = false;
        while (!covered) {
            String end = keyPrefixEnd(new String(cp, 0, n));
            covered = n == 0 || end.isEmpty() || (hicp.length > 0 && Arrays.compare(end.codePoints().toArray(), hicp) >= 0);
            if (!covered) {
                n--;
            }
        }
        return new String(cp, 0, n);
    }

    // The parts of a stream address that splitKeyAddr found: OK is false when
    // its key part is malformed, NAME is the path, RANGE the position range
    // after its `@`, and KEYSPEC the keys it names.
    public record KeyAddr(boolean ok, String name, String range, x2.Keyspec keyspec) {
    }

    // Split SPEC, a stream address, into NAME, the path it names, RANGE, the
    // position range after its `@`, and KEYSPEC, the keys it names, and return
    // ok false when its key part is malformed.  The grammar is
    //
    //     <path>[@<range>]
    //     <path>[@<range>][:<index>][<key>]
    //     <path>[@<range>][:<index>][<prefix>%]
    //     <path>[@<range>][:<index>][<beg>]..[<end>]
    //     <path>[@<range>][:<index>][<key>|<prefix>%]@<histrange>
    //
    // A path holds none of `@`, `:` and `[`, so the first of them ends it, and a
    // range holds neither `:` nor `[`, so the first of those ends the range.  A
    // range ahead of a key part comes back with the rest of the address, and every
    // reader refuses it, since a key names no position.  A bracket runs to
    // the first `]` after its `[` and holds one key, encoded (keyDecodeMaybe), so
    // it may hold `..`, `@` and `:` as they are and a `]` or a `%` escaped.  A
    // bracket ending in `%` names every key that starts with what stands before
    // the `%`, and an empty bracket is the prefix of every key.  Around `..` the
    // two brackets bound a range, an empty one an open end, and neither may be a
    // prefix.  An @ after the key part names positions of each key's history,
    // the way an @ after a path names positions of a stream, so `s[k]@-10..` is
    // the key's last ten values and `s:index[5]@-10..` the last ten records of
    // id 5.  An address with no bracket names no keys, and an index named with
    // no bracket is malformed.  The result holds what was split even when ok is
    // false.
    public static KeyAddr splitKeyAddr(String spec) {
        int endPath = spec.length();
        for (int i = spec.length() - 1; i >= 0; i--) {
            char c = spec.charAt(i);
            if (c == '@' || c == ':' || c == '[') {
                endPath = i;
            }
        }
        String name = spec.substring(0, endPath);
        String range = "";
        x2.Keyspec keyspec = new x2.Keyspec();
        String rest = spec.substring(endPath);
        boolean ok = true;
        if (rest.startsWith("@")) {
            int endRange = rest.length();
            for (int i = rest.length() - 1; i >= 1; i--) {
                if (rest.charAt(i) == ':' || rest.charAt(i) == '[') {
                    endRange = i;
                }
            }
            range = rest.substring(1, endRange);
            rest = rest.substring(endRange);
        }
        if (!rest.isEmpty()) {
            if (rest.startsWith(":")) {
                int open = rest.indexOf('[');
                ok = open > 1;
                // with no bracket, the index runs to the end
                keyspec.index = open < 0 ? rest.substring(1) : rest.substring(1, open);
                rest = ok ? rest.substring(open) : "";
            }
            int close = ok ? rest.indexOf(']') : -1;
            ok = ok && rest.startsWith("[") && close > 0;
            if (ok) {
                String beg = rest.substring(1, close);
                DecodedKey dec = keyDecodeMaybe(beg);
                keyspec.keyed = true;
                keyspec.beg = dec.out();
                keyspec.prefix = dec.prefix();
                ok = dec.ok();
                rest = rest.substring(close + 1);
                keyspec.range = rest.startsWith("..");
                keyspec.hist = !keyspec.range && rest.startsWith("@");
                keyspec.histrange = keyspec.hist ? rest.substring(1) : "";
                rest = keyspec.range ? rest.substring(2) : keyspec.hist ? "" : rest;
                ok = ok && !(keyspec.range && keyspec.prefix);
                keyspec.prefix = keyspec.prefix || (beg.isEmpty() && !keyspec.range);
            }
            if (ok && !rest.isEmpty()) {
                close = rest.indexOf(']');
                ok = keyspec.range && rest.startsWith("[") && close == rest.length() - 1;
                if (ok) {
                    DecodedKey dec = keyDecodeMaybe(rest.substring(1, close));
                    keyspec.end = dec.out();
                    ok = dec.ok() && !dec.prefix();
                }
            }
        }
        return new KeyAddr(ok, name, range, keyspec);
    }

    // The address of PATH followed by the key part KEYSPEC states, the inverse
    // of splitKeyAddr: each key encoded (keyEncode), a prefix closed by `%`, and
    // the prefix of every key written `[]`.
    public static String keyAddrStr(String path, x2.Keyspec keyspec) {
        StringBuilder ret = new StringBuilder();
        ret.append(path);
        if (!keyspec.index.isEmpty()) {
            ret.append(":").append(keyspec.index);
        }
        if (keyspec.keyed) {
            ret.append("[");
            keyEncode(keyspec.beg, ret);
            ret.append(keyspec.prefix && !keyspec.beg.isEmpty() ? "%]" : "]");
        }
        if (keyspec.range) {
            ret.append("..");
        }
        if (keyspec.range && !keyspec.end.isEmpty()) {
            ret.append("[");
            keyEncode(keyspec.end, ret);
            ret.append("]");
        }
        if (keyspec.hist) {
            ret.append("@").append(keyspec.histrange);
        }
        return ret.toString();
    }

    // Return the address of the keys of the stream PATH named by KEY: every key
    // that starts with KEY when PREFIX is set, and KEY alone when it is clear,
    // with KEY encoded (keyAddrStr).  With FOLLOW the address follows those keys
    // (`@..`), and without it reads each one's newest record once.
    public static String makeKeyAddr(String path, String key, boolean prefix, boolean follow) {
        x2.Keyspec keyspec = new x2.Keyspec();
        keyspec.keyed = true;
        keyspec.beg = key;
        keyspec.prefix = prefix;
        keyspec.hist = follow;
        keyspec.histrange = follow ? ".." : "";
        return keyAddrStr(path, keyspec);
    }

    // Turn KEYSPEC, a key address, into the key range a reader asks for, in
    // place.  One key is a range whose two ends are that key, which the
    // committer reads by the index's own rule, cut to the index's width or taken
    // as an id; the reader does not know which the index takes.  A prefix is the
    // range from the prefix to the first key past every key it starts
    // (keyPrefixEnd), so the empty prefix is the open range of every key the
    // index holds.  A key's history stays a read of that one key.
    public static void keyAddrRange(x2.Keyspec keyspec) {
        boolean point = keyspec.keyed && !keyspec.range && !keyspec.hist && !keyspec.prefix;
        boolean prefix = keyspec.keyed && !keyspec.hist && keyspec.prefix;
        if (point) {
            keyspec.end = keyspec.beg;
        }
        if (prefix) {
            keyspec.end = keyPrefixEnd(keyspec.beg);
            keyspec.prefix = false;
        }
        keyspec.range = keyspec.keyed && !keyspec.hist;
    }

    // What readDecimalMaybe read: OK says IN holds a decimal number of at most
    // MAX, and OUT is its value, read as far as the digits went.
    private record ParsedDecimal(boolean ok, long out) {
    }

    // Read IN, a decimal number, into OUT, and return whether IN holds one whose
    // value is at most MAX.  IN holds digits alone, so an empty text, a sign, a
    // space, a hex form or any character after the digits makes it malformed,
    // and so does a value past MAX.  A range names a position in decimal, and a
    // reader that took `1x` as 1 or `1..2..3` as 1..2 would read a range nobody
    // wrote.
    private static ParsedDecimal readDecimalMaybe(String in, long max) {
        boolean ok = !in.isEmpty();
        long out = 0;
        for (int i = 0; ok && i < in.length(); i++) {
            char c = in.charAt(i);
            long digit = c - '0';
            ok = c >= '0' && c <= '9' && out <= (max - digit) / 10;
            if (ok) {
                out = out * 10 + digit;
            }
        }
        return new ParsedDecimal(ok, out);
    }

    // Return A plus B, held at Long.MAX_VALUE or Long.MIN_VALUE where the sum
    // would pass it.  A position near either end of the range of a long, `inf`
    // taken as one message or a base of Long.MAX_VALUE with an offset, then
    // resolves to the end it reached.
    private static long addClamp(long a, long b) {
        long ret = 0;
        if (b > 0 && a > Long.MAX_VALUE - b) {
            ret = Long.MAX_VALUE;
        } else if (b < 0 && a < Long.MIN_VALUE - b) {
            ret = Long.MIN_VALUE;
        } else {
            ret = a + b;
        }
        return ret;
    }

    // What seqexprParseStr read: OK is false for text off the grammar, and OUT
    // is the endpoint, filled as far as the parse got.
    public record ParsedSeqexpr(boolean ok, x2.Seqexpr out) {
    }

    // Parse IN, one endpoint of a position range, into OUT, and return whether
    // IN is one.  The forms are
    //    <integer>                 absolute, base=N, off=0
    //    -<integer>                eof-relative shorthand: symbol=eof, off=-N
    //    eof | inf                 symbol=eof/inf, base=0, off=0
    //    eof('+'|'-')<integer>     symbol=eof, off=+/-N
    //    inf('+'|'-')<integer>     rejected (inf does not take an offset)
    //    <integer>('+'|'-')<integer>   symbol=abs, base=N, off=+/-M
    // An <integer> is decimal digits alone (readDecimalMaybe).  A base reaches
    // Long.MAX_VALUE and an offset the range of an int, so `eof-2147483648` reads
    // and `eof+2147483648` is refused.  At most one '+' or '-' follows the
    // optional leading '-' of the eof shorthand.  IN is refused when it is empty,
    // holds a character past a number, holds a number past its range, or takes
    // any other form.
    public static ParsedSeqexpr seqexprParseStr(String in) {
        x2.Seqexpr out = new x2.Seqexpr();
        boolean ok = !in.isEmpty();
        out.symbol = x2.Seqexpr.symbol_abs;
        out.base = 0;
        out.off = 0;
        boolean leadingNeg = ok && in.charAt(0) == '-';
        if (leadingNeg) {
            ParsedDecimal n = readDecimalMaybe(in.substring(1), -(long)Integer.MIN_VALUE);
            ok = n.ok();
            if (ok) {
                out.symbol = x2.Seqexpr.symbol_eof;
                out.off = (int)-n.out();
            }
        } else {
            // Find the operator splitting <prefix> [ ('+'|'-') <offset> ].
            // Skip position 0 so a leading sign (handled above) doesn't
            // count, and scan forward for the first '+' or '-'.
            int op = -1;
            for (int i = 0; ok && i < in.length(); i++) {
                char c = in.charAt(i);
                if (i > 0 && (c == '+' || c == '-')) {
                    op = i;
                    i = in.length();  // loop predicate ends naturally
                }
            }
            String prefix = op >= 0 ? in.substring(0, op) : in;
            String offstr = op >= 0 ? in.substring(op + 1) : "";
            if (prefix.equals("eof")) {
                out.symbol = x2.Seqexpr.symbol_eof;
            } else if (prefix.equals("inf")) {
                out.symbol = x2.Seqexpr.symbol_inf;
            } else {
                ParsedDecimal n = readDecimalMaybe(prefix, Long.MAX_VALUE);
                ok = ok && n.ok();
                if (ok) {
                    out.symbol = x2.Seqexpr.symbol_abs;
                    out.base = n.out();
                }
            }
            // Apply the offset if one was found.
            if (ok && op >= 0) {
                boolean neg = in.charAt(op) == '-';
                ParsedDecimal offN = readDecimalMaybe(offstr, neg ? -(long)Integer.MIN_VALUE : (long)Integer.MAX_VALUE);
                ok = offN.ok();
                ok = ok && out.symbol != x2.Seqexpr.symbol_inf;
                if (ok) {
                    out.off = (int)(neg ? -offN.out() : offN.out());
                }
            }
        }
        return new ParsedSeqexpr(ok, out);
    }

    // What msgrangeParseStr read: OK is false for text off the grammar, and OUT
    // is the range, filled as far as the parse got.
    public record ParsedMsgrange(boolean ok, x2.Msgrange out) {
    }

    // Parse a Msgrange from IN into OUT, and return whether IN is one.  The
    // grammar, which txt/exe/x2read/README.md documents for the reader:
    //    ""              -> whole stream, [open, eof)
    //    <seq>           -> single message @seq
    //    <seq>..         -> [seq, inf), follow
    //    ..<seq>         -> [open, seq)
    //    <seq>..<seq>    -> [a, b)
    // A range that states no left endpoint leaves it at the `open` symbol, which
    // resolves to the position the open answered with: zero for an ordinary open,
    // the checkpoint's position for a reference open.
    // Single-dash form `A-B` is intentionally not recognized as a range:
    // it parses as a Seqexpr with a negative offset under the single-message
    // branch, so `A-B` means seq A-B (eof-relative), not the interval [A,B).
    public static ParsedMsgrange msgrangeParseStr(String in) {
        x2.Msgrange out = new x2.Msgrange();
        out.beg.symbol = x2.Seqexpr.symbol_open;
        out.beg.base = 0;
        out.beg.off = 0;
        out.end.symbol = x2.Seqexpr.symbol_abs;
        out.end.base = 0;
        out.end.off = 0;
        out.follow = false;
        out.single = false;
        boolean ok = true;
        if (in.isEmpty()) {
            // empty range == [open, eof); leave defaults, set end=eof.
            out.end.symbol = x2.Seqexpr.symbol_eof;
        } else {
            // Find ".." separator.
            int sep = -1;
            for (int i = 0; i + 1 < in.length(); i++) {
                if (in.charAt(i) == '.' && in.charAt(i + 1) == '.') {
                    sep = i;
                    i = in.length();
                }
            }
            if (sep < 0) {
                // single-message form
                ParsedSeqexpr beg = seqexprParseStr(in);
                out.beg = beg.out();
                ok = beg.ok();
                out.single = ok;
            } else {
                String left = in.substring(0, sep);
                String right = in.substring(sep + 2);
                // Left endpoint
                if (!left.isEmpty()) {
                    ParsedSeqexpr beg = seqexprParseStr(left);
                    out.beg = beg.out();
                    ok = beg.ok();
                }
                // Right endpoint.  Empty == open upper (follow).
                // "inf" == open upper (follow) -- kept as synonym for ease
                // of migration of -end:inf cmdlines.
                if (!ok) {
                    // upstream parse error; nothing to do
                } else if (right.isEmpty()) {
                    out.follow = true;
                    out.end.symbol = x2.Seqexpr.symbol_inf;
                } else {
                    ParsedSeqexpr end = seqexprParseStr(right);
                    out.end = end.out();
                    ok = end.ok();
                    out.follow = ok && out.end.symbol == x2.Seqexpr.symbol_inf;
                }
            }
        }
        return new ParsedMsgrange(ok, out);
    }

    // Return the position E names against CURRENT_EOF and OPEN_BEG.  inf ->
    // Long.MAX_VALUE.  eof+/-off -> current_eof + off, open+/-off -> open_beg +
    // off, each sum held inside the range of a long (addClamp).  The floor of 0
    // is the Msgrange resolver's job, since it depends on which endpoint E is.
    private static long resolveSeqexpr(x2.Seqexpr e, long currentEof, long openBeg) {
        long ret = 0;
        if (e.symbol == x2.Seqexpr.symbol_abs) {
            ret = addClamp(e.base, e.off);
        } else if (e.symbol == x2.Seqexpr.symbol_eof) {
            ret = addClamp(currentEof, e.off);
        } else if (e.symbol == x2.Seqexpr.symbol_open) {
            ret = addClamp(openBeg, e.off);
        } else {
            ret = Long.MAX_VALUE;
        }
        return ret;
    }

    // The positions msgrangeResolve gives a range: BEG_SEQ, the first, and
    // END_SEQ, the one past the last.
    public record ResolvedRange(long begSeq, long endSeq) {
    }

    // Resolve R's symbolic endpoints to absolute seqs given CURRENT_EOF and
    // OPEN_BEG -- the stream's current end, and the position the open that
    // matched this stream says to start at.
    //
    // OPEN_BEG is what makes a resume work through the same range grammar every
    // other read uses.  A reader that names a group's reference (`/cut/x/cut^`)
    // states no left endpoint of its own: the whole point is that the checkpoint
    // states it, and the open-ack carries the component's position per stream.  So
    // an unstated left endpoint resolves to OPEN_BEG rather than to zero, and an
    // ordinary open -- which says nothing about a position and answers zero --
    // resolves it to the beginning of the stream exactly as before.
    //
    // Negatives are clamped to 0.  For single-seq form, end = beg+1, held at
    // Long.MAX_VALUE.  For follow ranges, end is left at Long.MAX_VALUE so the
    // caller knows there's no upper bound.
    public static ResolvedRange msgrangeResolve(x2.Msgrange r, long currentEof, long openBeg) {
        long begSeq = resolveSeqexpr(r.beg, currentEof, openBeg);
        long endSeq = 0;
        if (begSeq < 0) {
            begSeq = 0;
        }
        if (r.single) {
            endSeq = addClamp(begSeq, 1);
        } else if (r.follow) {
            endSeq = Long.MAX_VALUE;
        } else {
            endSeq = resolveSeqexpr(r.end, currentEof, openBeg);
            if (endSeq < 0) {
                endSeq = 0;
            }
        }
        return new ResolvedRange(begSeq, endSeq);
    }

    // TRUE when KEYSPEC follows its key or prefix: its window after the key part
    // is `..`, open at both ends, as in `s[k]@..` and `s[p%]@..`.  A follow reads
    // each key's newest value and then each newer value as it lands, and never
    // ends.  Every other window reads the key's history once: `s[k]@-10..` its
    // last ten values, `s[k]@..eof` every value it holds.
    public static boolean keyFollowQ(x2.Keyspec keyspec) {
        ParsedMsgrange range = msgrangeParseStr(keyspec.histrange);
        return keyspec.hist && range.ok() && range.out().follow && range.out().beg.symbol == x2.Seqexpr.symbol_open;
    }

    // The window of a key's history that keyHistWindowMaybe found: OK says
    // RANGE names one, and LASTN, START and END are its bounds.
    public record HistWindow(boolean ok, long lastn, long start, long end) {
    }

    // Return LASTN, START and END, the window of a key's history that RANGE
    // names, in the form an index-record read takes them, and whether RANGE
    // names one: the newest LASTN entries, or the whole history when it is 0,
    // from index seq START on and before END, or to the end when END is 0.  An
    // empty RANGE is every value; `N` is the one at N, `N..M` those from N up to
    // M, `..M` those before M, `-N..` and `eof-N..` the newest N, and `eof-1` the
    // newest.  A range whose end the history's own eof decides elsewhere, such
    // as `eof-5..eof-2`, needs the eof the reader does not have, and is refused,
    // as is one that follows the history past its end.  A window `N..M` whose end is at
    // or before its start names nothing, and is refused too: an end of 0 would
    // otherwise read as the open end it means on the wire, so `@..0` would read
    // every value.
    public static HistWindow keyHistWindowMaybe(String range) {
        x2.Msgrange r = new x2.Msgrange();
        boolean ok = true;
        if (!range.isEmpty()) {
            ParsedMsgrange parsed = msgrangeParseStr(range);
            r = parsed.out();
            ok = parsed.ok();
        }
        boolean begAbs = r.beg.symbol == x2.Seqexpr.symbol_abs;
        boolean begEof = r.beg.symbol == x2.Seqexpr.symbol_eof;
        boolean begOpen = r.beg.symbol == x2.Seqexpr.symbol_open;
        boolean endAbs = r.end.symbol == x2.Seqexpr.symbol_abs;
        boolean endOpen = r.end.symbol == x2.Seqexpr.symbol_inf || (r.end.symbol == x2.Seqexpr.symbol_eof && r.end.off == 0);
        long begAbsSeq = Math.max(0, addClamp(r.beg.base, r.beg.off));
        long lastn = 0;
        long start = 0;
        long end = 0;
        if (!ok || range.isEmpty()) {
            // malformed, or every value
        } else if (r.single && begAbs) {
            start = begAbsSeq;
            end = addClamp(begAbsSeq, 1);
        } else if (r.single && begEof) {
            ok = r.beg.off == -1;
            lastn = ok ? 1 : 0;
        } else if (r.single) {
            ok = false;
        } else if (begEof) {
            ok = r.beg.off < 0 && endOpen;
            lastn = ok ? -(long)r.beg.off : 0;
        } else if (begAbs || begOpen) {
            start = begAbs ? begAbsSeq : 0;
            end = endAbs ? Math.max(0, addClamp(r.end.base, r.end.off)) : 0;
            ok = endOpen || (endAbs && end > start);
        } else {
            ok = false;
        }
        return new HistWindow(ok, lastn, start, end);
    }
}
