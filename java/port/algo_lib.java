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
// Source: java/port/algo_lib.java
//

package port;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

// The part of the C++ algo_lib that the Java client shares, under its rules:
// an ssim tuple read as algo::Tuple_ReadStrptr reads one and a value printed
// as algo::strptr_PrintSsim prints it, a double printed as double_Print prints
// it, and a uuid printed and read as algo::Uuid prints and reads it.  Each rule
// is the one of the Go, Python, Rust and TypeScript ports.  The class holds no
// socket, clock or thread, so the x2cli library may use it.
public final class algo_lib {
    private algo_lib() {
    }

    // An ssim tuple: the head, the value of its first word, and the name:value
    // attributes after it, in order.
    public static final class Tuple {
        public String head = "";
        public final List<String[]> attrs = new ArrayList<>();

        // The value of the first attribute named KEY, or "".
        public String get(String key) {
            String ret = "";
            for (int i = attrs.size() - 1; i >= 0; i--) {
                if (attrs.get(i)[0].equals(key)) {
                    ret = attrs.get(i)[1];
                }
            }
            return ret;
        }
    }

    // The index of the first character of S from I on that is no white space.
    private static int skipWs(String s, int i) {
        int ret = i;
        while (ret < s.length() && " \t\r\n".indexOf(s.charAt(ret)) >= 0) {
            ret++;
        }
        return ret;
    }

    // The character that the digits of S from FROM on, at most MAX of them in
    // BASE, stand for, with the index after them in END[0]; -1 when no digit
    // is there.
    private static int digits(String s, int from, int max, int base, int[] end) {
        int n = 0;
        int j = from;
        while (j < s.length() && j < from + max && Character.digit(s.charAt(j), base) >= 0) {
            n = n * base + Character.digit(s.charAt(j), base);
            j++;
        }
        end[0] = j;
        return j > from ? n : -1;
    }

    // The C escape of S whose first character, the one after the backslash, is
    // at I, as algo::UnescapeC reads it: the character it stands for, with the
    // index after it in END[0], or -1 for an x with no hex digit and a
    // backslash at the end.
    private static int unescape(String s, int i, int[] end) {
        int ret = -1;
        if (i < s.length()) {
            char c = s.charAt(i);
            int simple = "abfnrtv".indexOf(c);
            if (simple >= 0) {
                ret = "\u0007\b\f\n\r\t\u000b".charAt(simple);
                end[0] = i + 1;
            } else if (c == 'x' || c == 'X') {
                ret = digits(s, i + 1, 2, 16, end);
            } else if (c >= '0' && c <= '7') {
                ret = digits(s, i, 3, 8, end);
            } else {
                ret = c;
                end[0] = i + 1;
            }
        }
        return ret;
    }

    // One word of S at I, as algo::cstring_ReadCmdarg reads it, with the index
    // after it in END[0].  A quoted word ends at its closing quote, and a
    // backslash inside it escapes the next character as in C.  A bare word
    // ends at white space or a bracket, and a bare name, which VALUE false asks
    // for, also at a colon.
    private static String word(String s, int i, boolean value, int[] end) {
        StringBuilder ret = new StringBuilder();
        int j = i;
        if (j < s.length() && (s.charAt(j) == '"' || s.charAt(j) == '\'')) {
            char q = s.charAt(j++);
            boolean done = false;
            while (!done && j < s.length()) {
                char c = s.charAt(j++);
                if (c == q) {
                    done = true;
                } else if (c == '\n' || c == '\r') {
                    j = s.length();
                } else if (c == '\\') {
                    int[] next = new int[1];
                    int e = unescape(s, j, next);
                    if (e < 0) {
                        j = s.length();
                    } else {
                        ret.append((char)e);
                        j = next[0];
                    }
                } else {
                    ret.append(c);
                }
            }
        } else {
            String stop = value ? "[]{}()\t \r\n" : "[]{}()\t \r\n:";
            while (j < s.length() && stop.indexOf(s.charAt(j)) < 0) {
                ret.append(s.charAt(j++));
            }
        }
        end[0] = j;
        return ret.toString();
    }

    // The tuple LINE holds, read as algo::Tuple_ReadStrptr reads one.  Reading
    // stops at a # outside a quote and at a word it can not start.
    public static Tuple readTuple(String line) {
        Tuple ret = new Tuple();
        boolean first = true;
        int i = skipWs(line, 0);
        boolean done = false;
        while (!done && i < line.length() && line.charAt(i) != '#') {
            int[] end = new int[1];
            String value = word(line, i, false, end);
            String name = "";
            if (end[0] < line.length() && line.charAt(end[0]) == ':') {
                name = value;
                value = word(line, end[0] + 1, true, end);
            }
            if (end[0] == i) {
                done = true;
            } else {
                if (first) {
                    ret.head = value;
                } else {
                    ret.attrs.add(new String[] {name, value});
                }
                first = false;
                i = skipWs(line, end[0]);
            }
        }
        return ret;
    }

    // The byte B as a backslash and three octal digits.
    private static String octal(int b) {
        return String.format("\\%03o", b);
    }

    // S as an ssim value, printed as algo::strptr_PrintSsim prints its UTF-8
    // bytes: bare when every byte is safe, else quoted with C and octal escapes.
    public static String ssimVal(String s) {
        boolean bare = !s.isEmpty();
        int nquote = 0;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            bare = bare && (c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c >= '0' && c <= '9' || "_;&*^%$@.!:,+/-".indexOf(c) >= 0);
            nquote += c == '\'' ? 1 : c == '"' ? -1 : 0;
        }
        String ret = s;
        if (!bare) {
            char q = nquote >= 0 ? '"' : '\'';
            StringBuilder out = new StringBuilder().append(q);
            for (int i = 0; i < s.length(); i += Character.charCount(s.codePointAt(i))) {
                int cp = s.codePointAt(i);
                if (cp >= 0xd800 && cp <= 0xdfff) {
                    // a lone surrogate: the bytes of its 3-byte form, which C++ reads as invalid UTF-8
                    out.append(octal(0xe0 | cp >> 12)).append(octal(0x80 | cp >> 6 & 0x3f)).append(octal(0x80 | cp & 0x3f));
                } else if (cp >= 0x80) {
                    out.appendCodePoint(cp);
                } else if (cp == q || cp == '\\') {
                    out.append('\\').append((char)cp);
                } else if (cp == '\n') {
                    out.append("\\n");
                } else if (cp == '\t') {
                    out.append("\\t");
                } else if (cp == '\r') {
                    out.append("\\r");
                } else if (cp < 0x20 || cp == 0x7f) {
                    out.append(octal(cp));
                } else {
                    out.append((char)cp);
                }
            }
            ret = out.append(q).toString();
        }
        return ret;
    }

    // One attribute of a printed ssim tuple: two spaces, KEY, a colon and
    // VALUE as an ssim value, as algo::Keyval prints it.
    public static String keyval(String key, Object value) {
        return "  " + key + ":" + ssimVal(String.valueOf(value));
    }

    // The 16 bytes V as algo::Uuid_Print prints an algo.Uuid: lowercase hex in
    // the groups 8-4-4-4-12, joined by dashes.
    public static String uuid(byte[] v) {
        StringBuilder ret = new StringBuilder();
        for (int i = 0; i < 16; i++) {
            if (i == 4 || i == 6 || i == 8 || i == 10) {
                ret.append('-');
            }
            ret.append(String.format("%02x", v[i] & 0xff));
        }
        return ret.toString();
    }

    // The 16 bytes TEXT holds as hex, as algo::Uuid_ReadStrptrMaybe reads
    // them: 16 pairs of hex digits, with a dash allowed before any pair, and
    // nothing after the last pair; null for any other text.
    public static byte[] readUuid(String text) {
        byte[] ret = new byte[16];
        int pos = 0;
        int index = 0;
        boolean ok = true;
        while (ok && index < 16 && pos < text.length()) {
            if (text.charAt(pos) == '-') {
                pos++;
            } else {
                int hi = Character.digit(text.charAt(pos), 16);
                int lo = pos + 1 < text.length() ? Character.digit(text.charAt(pos + 1), 16) : -1;
                ok = hi >= 0 && lo >= 0;
                ret[index] = (byte)(ok ? hi * 16 + lo : 0);
                pos += 2;
                index++;
            }
        }
        return ok && index == 16 && pos == text.length() ? ret : null;
    }

    // V as the C++ tools print a double, with C's printf %g: six significant
    // digits, trailing zeros dropped, and an exponent for a magnitude below
    // 1e-4 or from 1e6 up.
    public static String doubleText(double v) {
        String ret = String.valueOf(v);
        if (Double.isFinite(v)) {
            // the exponent of V rounded to six digits picks the form, as in C
            String sci = String.format(Locale.ROOT, "%.5e", v);
            int e = sci.indexOf('e');
            int exp = Integer.parseInt(sci.substring(e + 1));
            if (exp >= -4 && exp < 6) {
                ret = trimFraction(String.format(Locale.ROOT, "%." + (5 - exp) + "f", v));
            } else {
                ret = trimFraction(sci.substring(0, e)) + "e" + (exp < 0 ? "-" : "+") + String.format(Locale.ROOT, "%02d", Math.abs(exp));
            }
        }
        return ret;
    }

    // S, a decimal number, without the trailing zeros of its fraction, and
    // without its point when no fraction is left.
    static String trimFraction(String s) {
        String ret = s;
        if (ret.indexOf('.') >= 0) {
            ret = ret.replaceAll("0+$", "");
            ret = ret.endsWith(".") ? ret.substring(0, ret.length() - 1) : ret;
        }
        return ret;
    }
}
