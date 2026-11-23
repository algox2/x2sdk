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
// Source: java/test/x2/MsgrangeTest.java
//

package x2;

import gen.x2;
import port.lib_x2prot;

import java.util.Objects;

// The stream addresses of the Java port of lib_x2prot (port.lib_x2prot),
// checked case for case against the C++ unit tests unittest_lib_x2prot_KeyAddr,
// KeyAddrRange and KeyHistWindow in cpp/atf_unit/lib_x2prot.cpp and
// unittest_lib_x2cli_MsgrangeParse in cpp/atf_unit/lib_x2cli.cpp.  A key is a
// String here, so each C++ case of a 0xff byte becomes its case of U+10FFFF.
// Run it with java -cp <classes> x2.MsgrangeTest; it exits 1 on a failure.
public final class MsgrangeTest {
    private MsgrangeTest() {
    }

    // The largest code point, the last character a key may end in, as a String.
    static final String MAXCP = new String(Character.toChars(Character.MAX_CODE_POINT));

    public static void main(String[] args) {
        keyAddr();
        keyAddrRange();
        keyHistWindow();
        msgrangeParse();
        System.out.println(Check.nfail == 0 ? "PASS" : "FAILED " + Check.nfail);
        System.exit(Check.nfail == 0 ? 0 : 1);
    }

    // Check that GOT equals WANT, and print WHAT with both when it does not.
    static void cmp(Object got, Object want, String what) {
        boolean same = Objects.equals(got, want);
        Check.ok(same, what + (same ? "" : ": got " + got + ", want " + want));
    }

    // The address SPEC parsed by splitKeyAddr, printed as name, range and key
    // part: ok:<bool> name:<path> range:<range> keyspec:<Keyspec>.
    static String keyAddrResult(String spec) {
        lib_x2prot.KeyAddr a = lib_x2prot.splitKeyAddr(spec);
        x2.Keyspec k = a.keyspec();
        return "ok:" + (a.ok() ? "Y" : "N") + " name:" + a.name() + " range:" + a.range() + " keyed:" + (k.keyed ? "Y" : "N")
            + " index:" + k.index + " beg:" + k.beg + " prefix:" + (k.prefix ? "Y" : "N") + " end:" + k.end + " range:"
            + (k.range ? "Y" : "N");
    }

    // Check that splitKeyAddr splits SPEC into WANT, as keyAddrResult prints it.
    static void keyAddrCase(String spec, String want) {
        cmp(keyAddrResult(spec), want, "splitKeyAddr " + spec);
    }

    // Split stream addresses with splitKeyAddr, and print them back with
    // keyAddrStr:
    // 1. Split addresses with a key, a prefix, a key range, a declared index, a
    //    position range ahead of the key part and a history window after it.
    // 2. Check that a bracket holds one key up to its first `]`, so `..`, `@` and
    //    `:` inside it belong to the key.
    // 3. Check that a bracket ending in `%` and an empty bracket are prefixes, and
    //    that `%` and two hex digits decode to one byte, a zero byte included.
    // 4. Check that an unclosed bracket, junk after the last bracket, a bad escape
    //    and a prefix around `..` are malformed.
    // 5. Check that keyAddrStr encodes `%`, `]` and control bytes, closes a prefix
    //    with `%`, and writes the prefix of every key as `[]`.
    // 6. Check that keyFollowQ holds for the window `..` and for no other.
    // 7. Check that escaped bytes decode as UTF-8, and that a byte that is no part
    //    of a UTF-8 character decodes to U+FFFD.
    static void keyAddr() {
        keyAddrCase("/public/kv", "ok:Y name:/public/kv range: keyed:N index: beg: prefix:N end: range:N");
        keyAddrCase("/public/kv@5..9", "ok:Y name:/public/kv range:5..9 keyed:N index: beg: prefix:N end: range:N");
        keyAddrCase("/public/kv[orders:1]", "ok:Y name:/public/kv range: keyed:Y index: beg:orders:1 prefix:N end: range:N");
        keyAddrCase("/public/kv[]", "ok:Y name:/public/kv range: keyed:Y index: beg: prefix:Y end: range:N");
        keyAddrCase("/public/kv[a..x]..[b]", "ok:Y name:/public/kv range: keyed:Y index: beg:a..x prefix:N end:b range:Y");
        keyAddrCase("/public/kv[a]..", "ok:Y name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:Y");
        keyAddrCase("/public/kv[]..[b]", "ok:Y name:/public/kv range: keyed:Y index: beg: prefix:N end:b range:Y");
        keyAddrCase("/fraud/tx:card[5]..[9]", "ok:Y name:/fraud/tx range: keyed:Y index:card beg:5 prefix:N end:9 range:Y");
        keyAddrCase("/sys/cmd[x2db.acl:/cut@all]", "ok:Y name:/sys/cmd range: keyed:Y index: beg:x2db.acl:/cut@all prefix:N end: range:N");
        keyAddrCase("/sys/cmd@..eof[x2db.path:]", "ok:Y name:/sys/cmd range:..eof keyed:Y index: beg:x2db.path: prefix:N end: range:N");
        keyAddrCase("/public/kv[a", "ok:N name:/public/kv range: keyed:N index: beg: prefix:N end: range:N");
        keyAddrCase("/public/kv[a]x", "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N");
        keyAddrCase("/public/kv[a]..[b]x", "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:Y");
        keyAddrCase("/fraud/tx:card", "ok:N name:/fraud/tx range: keyed:N index:card beg: prefix:N end: range:N");
        keyAddrCase("/sys/cmd[x2db.%]", "ok:Y name:/sys/cmd range: keyed:Y index: beg:x2db. prefix:Y end: range:N");
        keyAddrCase("/sys/cmd:kv[x2db.x2node:%]", "ok:Y name:/sys/cmd range: keyed:Y index:kv beg:x2db.x2node: prefix:Y end: range:N");
        keyAddrCase("/public/kv[%]", "ok:Y name:/public/kv range: keyed:Y index: beg: prefix:Y end: range:N");
        keyAddrCase("/public/kv[a%25b]", "ok:Y name:/public/kv range: keyed:Y index: beg:a%b prefix:N end: range:N");
        keyAddrCase("/public/kv[a%5Db]", "ok:Y name:/public/kv range: keyed:Y index: beg:a]b prefix:N end: range:N");
        keyAddrCase("/public/kv[a%5db%]", "ok:Y name:/public/kv range: keyed:Y index: beg:a]b prefix:Y end: range:N");
        keyAddrCase("/public/kv[a%5]", "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N");
        keyAddrCase("/public/kv[a%zz]", "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N");
        keyAddrCase("/public/kv[a%]..[b]", "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:Y end: range:Y");
        keyAddrCase("/public/kv[a]..[b%]", "ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end:b range:Y");
        lib_x2prot.KeyAddr a = lib_x2prot.splitKeyAddr("/fraud/tx:card[5]..[9]");
        Check.ok(a.ok(), "splitKeyAddr /fraud/tx:card[5]..[9] is ok");
        cmp(lib_x2prot.keyAddrStr(a.name(), a.keyspec()), "/fraud/tx:card[5]..[9]", "keyAddrStr prints /fraud/tx:card[5]..[9] back");
        // an @ after one key names positions of that key's history
        a = lib_x2prot.splitKeyAddr("/public/kv[a@b]@-10..");
        Check.ok(a.ok(), "splitKeyAddr /public/kv[a@b]@-10.. is ok");
        cmp(a.keyspec().hist, true, "/public/kv[a@b]@-10.. is a history");
        cmp(a.keyspec().histrange, "-10..", "/public/kv[a@b]@-10.. has the window -10..");
        cmp(a.keyspec().beg, "a@b", "/public/kv[a@b]@-10.. has the key a@b");
        cmp(lib_x2prot.keyAddrStr(a.name(), a.keyspec()), "/public/kv[a@b]@-10..", "keyAddrStr prints /public/kv[a@b]@-10.. back");
        // and after an id of a named index, positions of that id's records
        a = lib_x2prot.splitKeyAddr("/public/users:all[5]@-3..");
        Check.ok(a.ok(), "splitKeyAddr /public/users:all[5]@-3.. is ok");
        cmp(a.keyspec().hist, true, "/public/users:all[5]@-3.. is a history");
        cmp(a.keyspec().index, "all", "/public/users:all[5]@-3.. names the index all");
        cmp(a.keyspec().beg, "5", "/public/users:all[5]@-3.. has the key 5");
        cmp(a.keyspec().histrange, "-3..", "/public/users:all[5]@-3.. has the window -3..");
        cmp(lib_x2prot.keyAddrStr(a.name(), a.keyspec()), "/public/users:all[5]@-3..", "keyAddrStr prints /public/users:all[5]@-3.. back");
        keyAddrCase("/public/users:all[5]..[9]@-3..", "ok:N name:/public/users range: keyed:Y index:all beg:5 prefix:N end: range:Y");
        // a prefix takes a history window too, and prints back with its %
        a = lib_x2prot.splitKeyAddr("/sys/cmd[x2db.x2node:%]@-1..");
        Check.ok(a.ok(), "splitKeyAddr /sys/cmd[x2db.x2node:%]@-1.. is ok");
        cmp(a.keyspec().hist, true, "/sys/cmd[x2db.x2node:%]@-1.. is a history");
        cmp(a.keyspec().prefix, true, "/sys/cmd[x2db.x2node:%]@-1.. is a prefix");
        cmp(lib_x2prot.keyAddrStr(a.name(), a.keyspec()), "/sys/cmd[x2db.x2node:%]@-1..", "keyAddrStr prints /sys/cmd[x2db.x2node:%]@-1.. back");
        a = lib_x2prot.splitKeyAddr("/public/kv[%]");
        Check.ok(a.ok(), "splitKeyAddr /public/kv[%] is ok");
        cmp(lib_x2prot.keyAddrStr(a.name(), a.keyspec()), "/public/kv[]", "keyAddrStr prints /public/kv[%] as /public/kv[]");
        a = lib_x2prot.splitKeyAddr("/public/kv[a%25b%5D]..[c%5d]");
        Check.ok(a.ok(), "splitKeyAddr /public/kv[a%25b%5D]..[c%5d] is ok");
        cmp(lib_x2prot.keyAddrStr(a.name(), a.keyspec()), "/public/kv[a%25b%5D]..[c%5D]", "keyAddrStr escapes % and ] in both keys");
        x2.Keyspec keyspec = new x2.Keyspec();
        keyspec.keyed = true;
        keyspec.beg = "a\u0001b";
        cmp(lib_x2prot.keyAddrStr("/public/kv", keyspec), "/public/kv[a%01b]", "keyAddrStr escapes a control character");
        // a binary key, zero bytes included, decodes whole and prints back
        a = lib_x2prot.splitKeyAddr("/public/kv[%00%01%00%0Eg%00]");
        Check.ok(a.ok(), "splitKeyAddr /public/kv[%00%01%00%0Eg%00] is ok");
        cmp(a.keyspec().beg, "\u0000\u0001\u0000\u000eg\u0000", "/public/kv[%00%01%00%0Eg%00] decodes to six bytes");
        cmp(lib_x2prot.keyAddrStr("/public/kv", a.keyspec()), "/public/kv[%00%01%00%0Eg%00]", "keyAddrStr prints the binary key back");
        // the window .. follows; every other window, and none, reads once
        cmp(lib_x2prot.keyFollowQ(lib_x2prot.splitKeyAddr("/sys/cmd[x2db.x2node:%]@..").keyspec()), true, "keyFollowQ /sys/cmd[x2db.x2node:%]@..");
        cmp(lib_x2prot.keyFollowQ(lib_x2prot.splitKeyAddr("/public/kv[a]@..").keyspec()), true, "keyFollowQ /public/kv[a]@..");
        cmp(lib_x2prot.keyFollowQ(lib_x2prot.splitKeyAddr("/public/kv[a]@-1..").keyspec()), false, "keyFollowQ /public/kv[a]@-1..");
        cmp(lib_x2prot.keyFollowQ(lib_x2prot.splitKeyAddr("/public/kv[a]@..eof").keyspec()), false, "keyFollowQ /public/kv[a]@..eof");
        cmp(lib_x2prot.keyFollowQ(lib_x2prot.splitKeyAddr("/public/kv[a]@").keyspec()), false, "keyFollowQ /public/kv[a]@");
        cmp(lib_x2prot.keyFollowQ(lib_x2prot.splitKeyAddr("/public/kv[a]").keyspec()), false, "keyFollowQ /public/kv[a]");
        // a key is UTF-8: escapes of a character's bytes decode to the character,
        // and a byte that is no part of one decodes to U+FFFD
        cmp(lib_x2prot.splitKeyAddr("/public/kv[%C3%A9té]").keyspec().beg, "été", "[%C3%A9té] decodes to été");
        cmp(lib_x2prot.splitKeyAddr("/public/kv[a%FF]").keyspec().beg, "a�", "[a%FF] decodes to a and U+FFFD");
        cmp(lib_x2prot.makeKeyAddr("/public/kv", "é%", true, true), "/public/kv[é%25%]@..", "makeKeyAddr writes a prefix follow");
    }

    // The key range a reader asks for at the address SPEC, printed as
    // beg:<key> end:<key> range:<bool>, with a zero character in the end key
    // shown as \0.
    static String keyAddrRangeResult(String spec) {
        lib_x2prot.KeyAddr a = lib_x2prot.splitKeyAddr(spec);
        Check.ok(a.ok(), "splitKeyAddr " + spec + " is ok");
        x2.Keyspec k = a.keyspec();
        lib_x2prot.keyAddrRange(k);
        return "beg:" + k.beg + " end:" + k.end.replace("\u0000", "\\0") + " range:" + (k.range ? "Y" : "N");
    }

    // Check that keyAddrRange turns SPEC into WANT, as keyAddrRangeResult
    // prints it.
    static void keyAddrRangeCase(String spec, String want) {
        cmp(keyAddrRangeResult(spec), want, "keyAddrRange " + spec);
    }

    // Turn key addresses into the key ranges a reader asks for, and check that:
    // 1. One key is a range whose two ends are that key, for a declared index's
    //    id as for a key string, since only the committer knows which rule the
    //    index reads it by.
    // 2. A prefix is the range from the prefix to the first key past it, and the
    //    empty prefix the open range of every key.
    // 3. A key's history, an id's or a prefix's included, stays a history read.
    // 4. keyPrefixEnd drops trailing U+10FFFF, raises a last code point past the
    //    surrogates, and gives a prefix of U+10FFFF alone an open end.
    // 5. keyRangePrefix gives back the prefix of a prefix read's range, the
    //    common prefix of a range inside one prefix, and the empty prefix for a
    //    range whose keys share none or whose end is open.
    static void keyAddrRange() {
        keyAddrRangeCase("/fraud/tx:card[5]", "beg:5 end:5 range:Y");
        keyAddrRangeCase("/fraud/tx:card[]", "beg: end: range:Y");
        keyAddrRangeCase("/fraud/tx:card[5]..[9]", "beg:5 end:9 range:Y");
        keyAddrRangeCase("/public/kv[]", "beg: end: range:Y");
        keyAddrRangeCase("/public/kv[a]", "beg:a end:a range:Y");
        keyAddrRangeCase("/public/kv[a]..[m]", "beg:a end:m range:Y");
        keyAddrRangeCase("/public/kv[a]@-2..", "beg:a end: range:N");
        keyAddrRangeCase("/fraud/tx:card[5]@-2..", "beg:5 end: range:N");
        keyAddrRangeCase("/public/kv[ab%]", "beg:ab end:ac range:Y");
        keyAddrRangeCase("/public/kv[%]", "beg: end: range:Y");
        keyAddrRangeCase("/public/kv[ab%]@-1..", "beg:ab end: range:N");
        cmp(lib_x2prot.keyPrefixEnd("a" + MAXCP + MAXCP), "b", "keyPrefixEnd a U+10FFFF U+10FFFF");
        cmp(lib_x2prot.keyPrefixEnd(MAXCP), "", "keyPrefixEnd U+10FFFF");
        cmp(lib_x2prot.keyPrefixEnd(""), "", "keyPrefixEnd of the empty prefix");
        cmp(lib_x2prot.keyPrefixEnd("퟿"), "", "keyPrefixEnd U+D7FF steps past the surrogates");
        cmp(lib_x2prot.keyRangePrefix("user/", "user0"), "user/", "keyRangePrefix user/ user0");
        cmp(lib_x2prot.keyRangePrefix("x2db.token:", lib_x2prot.keyPrefixEnd("x2db.token:")), "x2db.token:", "keyRangePrefix of a prefix read");
        cmp(lib_x2prot.keyRangePrefix("user/1", "user/5"), "user/", "keyRangePrefix user/1 user/5");
        cmp(lib_x2prot.keyRangePrefix("ab" + MAXCP, "ac"), "ab" + MAXCP, "keyRangePrefix ab U+10FFFF, ac");
        cmp(lib_x2prot.keyRangePrefix("a", "m"), "", "keyRangePrefix a m");
        cmp(lib_x2prot.keyRangePrefix("user/", ""), "", "keyRangePrefix user/ to an open end");
        cmp(lib_x2prot.keyRangePrefix("", ""), "", "keyRangePrefix of the empty range");
    }

    // Check that keyHistWindowMaybe reads RANGE as OK, and when OK, as the
    // window LASTN, START and END.
    static void histCase(String range, boolean ok, long lastn, long start, long end) {
        lib_x2prot.HistWindow w = lib_x2prot.keyHistWindowMaybe(range);
        boolean same = w.ok() == ok && (!ok || (w.lastn() == lastn && w.start() == start && w.end() == end));
        Check.ok(same, "keyHistWindowMaybe " + range + (same ? "" : ": got " + w));
    }

    // The window of a key's history is the newest LASTN entries, or the whole
    // history, from START on and before END: every form a reader can place maps
    // onto those three, and one whose end only the history's own eof could
    // place is refused.
    static void keyHistWindow() {
        histCase("", true, 0, 0, 0);
        histCase("3", true, 0, 3, 4);
        histCase("1..3", true, 0, 1, 3);
        histCase("2..", true, 0, 2, 0);
        histCase("-10..", true, 10, 0, 0);
        histCase("eof-1", true, 1, 0, 0);
        histCase("eof-5..eof-2", false, 0, 0, 0);
        histCase("eof-3", false, 0, 0, 0);
        cmp(lib_x2prot.keyHistWindowMaybe("eof-3").lastn(), 0L, "keyHistWindowMaybe eof-3 leaves lastn 0");
        histCase("..3", true, 0, 0, 3);
        histCase("..0", false, 0, 0, 0);
        histCase("2..0", false, 0, 0, 0);
        histCase("5..3", false, 0, 0, 0);
        histCase("eof-2147483648..", true, 2147483648L, 0, 0);
        histCase("eof+3..", false, 0, 0, 0);
        cmp(lib_x2prot.keyHistWindowMaybe("eof+3..").lastn(), 0L, "keyHistWindowMaybe eof+3.. leaves lastn 0");
        histCase("9223372036854775807+5", true, 0, Long.MAX_VALUE, Long.MAX_VALUE);
        histCase("3x", false, 0, 0, 0);
    }

    // Check that the endpoint E of the range IN is (SYMBOL, BASE, OFF); ROLE
    // names the endpoint, beg or end.
    static void chkExpr(String in, String role, x2.Seqexpr e, int symbol, long base, int off) {
        boolean same = e.symbol == symbol && e.base == base && e.off == off;
        Check.ok(same, "msgrangeParseStr " + in + " " + role + (same ? "" : ": got " + x2.Seqexpr.symbol_print(e.symbol) + " "
            + e.base + " " + e.off));
    }

    // Check that IN parses, and resolves to [WANT_BEG, WANT_END) against the eof
    // EOF, as an ordinary open resolves it: one that states no start position,
    // so its open_beg is zero.
    static void chkResolve(String in, long eof, long wantBeg, long wantEnd) {
        chkResolveOpen(in, eof, 0, wantBeg, wantEnd);
    }

    // Check that IN parses, and resolves to [WANT_BEG, WANT_END) as a reference
    // open resolves it: the open answered OPEN_BEG for this stream, which is
    // where a range that states no left endpoint of its own begins.
    static void chkResolveOpen(String in, long eof, long openBeg, long wantBeg, long wantEnd) {
        lib_x2prot.ParsedMsgrange p = lib_x2prot.msgrangeParseStr(in);
        lib_x2prot.ResolvedRange r = lib_x2prot.msgrangeResolve(p.out(), eof, openBeg);
        boolean same = p.ok() && r.begSeq() == wantBeg && r.endSeq() == wantEnd;
        Check.ok(same, "msgrangeResolve " + in + " eof " + eof + " open " + openBeg + (same ? "" : ": got " + p.ok() + " " + r));
    }

    // Parse and resolve a position range in every form of its grammar
    // (txt/exe/x2read/README.md), and check what each one names:
    // 1. Parse every production, and check each endpoint's symbol, base and
    //    offset.
    // 2. Check that malformed text is refused: a bare operator, junk, an offset
    //    on inf, a character after a number, a sign the grammar has no place
    //    for, a hex form, a space, a base past Long.MAX_VALUE and an offset past
    //    the range of an int.
    // 3. Resolve ranges against an eof, and check that a negative position
    //    clamps to 0 and a sum past the range of a long holds at
    //    Long.MAX_VALUE.
    // 4. Resolve against the position a reference open answered, and check that
    //    it starts a range with no left endpoint of its own.
    static void msgrangeParse() {
        // empty range -> whole stream, [open, eof): the left endpoint is
        // unstated, so the open that matched the stream supplies it
        lib_x2prot.ParsedMsgrange p = lib_x2prot.msgrangeParseStr("");
        Check.ok(p.ok() && !p.out().single && !p.out().follow, "msgrangeParseStr of the empty range");
        chkExpr("", "beg", p.out().beg, x2.Seqexpr.symbol_open, 0, 0);
        chkExpr("", "end", p.out().end, x2.Seqexpr.symbol_eof, 0, 0);

        // single @N
        p = lib_x2prot.msgrangeParseStr("10");
        Check.ok(p.ok() && p.out().single, "msgrangeParseStr 10 is one position");
        chkExpr("10", "beg", p.out().beg, x2.Seqexpr.symbol_abs, 10, 0);

        // single @-5 -> eof-5
        p = lib_x2prot.msgrangeParseStr("-5");
        Check.ok(p.ok() && p.out().single, "msgrangeParseStr -5 is one position");
        chkExpr("-5", "beg", p.out().beg, x2.Seqexpr.symbol_eof, 0, -5);

        // single @eof
        p = lib_x2prot.msgrangeParseStr("eof");
        Check.ok(p.ok() && p.out().single, "msgrangeParseStr eof is one position");
        chkExpr("eof", "beg", p.out().beg, x2.Seqexpr.symbol_eof, 0, 0);

        // single @eof+10
        p = lib_x2prot.msgrangeParseStr("eof+10");
        Check.ok(p.ok(), "msgrangeParseStr eof+10 is ok");
        chkExpr("eof+10", "beg", p.out().beg, x2.Seqexpr.symbol_eof, 0, 10);

        // single @100-5  (abs 100 - 5 = 95 single)
        p = lib_x2prot.msgrangeParseStr("100-5");
        Check.ok(p.ok(), "msgrangeParseStr 100-5 is ok");
        chkExpr("100-5", "beg", p.out().beg, x2.Seqexpr.symbol_abs, 100, -5);

        // A..B
        p = lib_x2prot.msgrangeParseStr("10..20");
        Check.ok(p.ok() && !p.out().single && !p.out().follow, "msgrangeParseStr 10..20 is a bounded range");
        chkExpr("10..20", "beg", p.out().beg, x2.Seqexpr.symbol_abs, 10, 0);
        chkExpr("10..20", "end", p.out().end, x2.Seqexpr.symbol_abs, 20, 0);

        // A..  -> follow
        p = lib_x2prot.msgrangeParseStr("100..");
        Check.ok(p.ok() && p.out().follow, "msgrangeParseStr 100.. follows");
        chkExpr("100..", "beg", p.out().beg, x2.Seqexpr.symbol_abs, 100, 0);
        chkExpr("100..", "end", p.out().end, x2.Seqexpr.symbol_inf, 0, 0);

        // A..inf  synonym for A..
        p = lib_x2prot.msgrangeParseStr("100..inf");
        Check.ok(p.ok() && p.out().follow, "msgrangeParseStr 100..inf follows");

        // ..B  -- left endpoint unstated
        p = lib_x2prot.msgrangeParseStr("..20");
        Check.ok(p.ok() && !p.out().follow, "msgrangeParseStr ..20 is a bounded range");
        chkExpr("..20", "beg", p.out().beg, x2.Seqexpr.symbol_open, 0, 0);
        chkExpr("..20", "end", p.out().end, x2.Seqexpr.symbol_abs, 20, 0);

        // ..  -> [open, inf) follow
        p = lib_x2prot.msgrangeParseStr("..");
        Check.ok(p.ok() && p.out().follow, "msgrangeParseStr .. follows");
        chkExpr("..", "beg", p.out().beg, x2.Seqexpr.symbol_open, 0, 0);

        // eof..
        p = lib_x2prot.msgrangeParseStr("eof..");
        Check.ok(p.ok() && p.out().follow, "msgrangeParseStr eof.. follows");
        chkExpr("eof..", "beg", p.out().beg, x2.Seqexpr.symbol_eof, 0, 0);

        // -20..-10
        p = lib_x2prot.msgrangeParseStr("-20..-10");
        Check.ok(p.ok(), "msgrangeParseStr -20..-10 is ok");
        chkExpr("-20..-10", "beg", p.out().beg, x2.Seqexpr.symbol_eof, 0, -20);
        chkExpr("-20..-10", "end", p.out().end, x2.Seqexpr.symbol_eof, 0, -10);

        // 10..eof+10  (mixed)
        p = lib_x2prot.msgrangeParseStr("10..eof+10");
        Check.ok(p.ok(), "msgrangeParseStr 10..eof+10 is ok");
        chkExpr("10..eof+10", "beg", p.out().beg, x2.Seqexpr.symbol_abs, 10, 0);
        chkExpr("10..eof+10", "end", p.out().end, x2.Seqexpr.symbol_eof, 0, 10);

        // Error cases: a bare @ (leading char), inf with an offset, junk, and an
        // offset operator with no digits after it
        for (String bad : new String[] {"@", "inf+1", "abc", "10..abc", "0-", "0+", "eof-", "0-..10"}) {
            Check.ok(!lib_x2prot.msgrangeParseStr(bad).ok(), "msgrangeParseStr refuses " + bad);
        }
        // a number is decimal digits alone
        for (String bad : new String[] {"1x", "1..2..3", "eof+10-5", "-", "..-", "--5", "+5", "eof++5", "0x10", " 5", "5 "}) {
            Check.ok(!lib_x2prot.msgrangeParseStr(bad).ok(), "msgrangeParseStr refuses " + bad);
        }
        // a base reaches Long.MAX_VALUE, and an offset the range of an int
        p = lib_x2prot.msgrangeParseStr("9223372036854775807");
        Check.ok(p.ok(), "msgrangeParseStr 9223372036854775807 is ok");
        chkExpr("9223372036854775807", "beg", p.out().beg, x2.Seqexpr.symbol_abs, Long.MAX_VALUE, 0);
        Check.ok(!lib_x2prot.msgrangeParseStr("9223372036854775808").ok(), "msgrangeParseStr refuses 9223372036854775808");
        Check.ok(!lib_x2prot.msgrangeParseStr("99999999999999999999").ok(), "msgrangeParseStr refuses 99999999999999999999");
        p = lib_x2prot.msgrangeParseStr("eof-2147483648");
        Check.ok(p.ok(), "msgrangeParseStr eof-2147483648 is ok");
        chkExpr("eof-2147483648", "beg", p.out().beg, x2.Seqexpr.symbol_eof, 0, Integer.MIN_VALUE);
        p = lib_x2prot.msgrangeParseStr("-2147483648");
        Check.ok(p.ok(), "msgrangeParseStr -2147483648 is ok");
        chkExpr("-2147483648", "beg", p.out().beg, x2.Seqexpr.symbol_eof, 0, Integer.MIN_VALUE);
        Check.ok(!lib_x2prot.msgrangeParseStr("-2147483649").ok(), "msgrangeParseStr refuses -2147483649");
        p = lib_x2prot.msgrangeParseStr("eof+2147483647");
        Check.ok(p.ok(), "msgrangeParseStr eof+2147483647 is ok");
        chkExpr("eof+2147483647", "beg", p.out().beg, x2.Seqexpr.symbol_eof, 0, Integer.MAX_VALUE);
        Check.ok(!lib_x2prot.msgrangeParseStr("eof+2147483648").ok(), "msgrangeParseStr refuses eof+2147483648");
        Check.ok(!lib_x2prot.msgrangeParseStr("eof-4294967297").ok(), "msgrangeParseStr refuses eof-4294967297");

        // Resolve coverage
        chkResolve("", 100, 0, 100);
        chkResolve("0..10", 100, 0, 10);
        chkResolve("eof", 100, 100, 101);
        chkResolve("-10", 100, 90, 91);
        chkResolve("-10..eof", 100, 90, 100);
        chkResolve("-20..-10", 100, 80, 90);
        chkResolve("10..eof+10", 100, 10, 110);
        chkResolve("100..", 50, 100, Long.MAX_VALUE);
        chkResolve("100..inf", 50, 100, Long.MAX_VALUE);
        chkResolve("..50", 100, 0, 50);
        // Negative clamping: -100 with eof=5 -> -95 clamped to 0
        chkResolve("-100", 5, 0, 1);
        // A sum past the range of a long holds at Long.MAX_VALUE
        chkResolve("inf", 100, Long.MAX_VALUE, Long.MAX_VALUE);
        chkResolve("9223372036854775807", 100, Long.MAX_VALUE, Long.MAX_VALUE);
        chkResolve("9223372036854775807+5", 100, Long.MAX_VALUE, Long.MAX_VALUE);
        chkResolve("eof+2147483647", Long.MAX_VALUE - 1, Long.MAX_VALUE, Long.MAX_VALUE);

        // A reference open answers a position per stream, and that position is
        // where a range with no left endpoint of its own begins -- which is how
        // `x2read /cut/x/cut^` resumes at the checkpoint instead of at zero.
        chkResolveOpen("", 100, 40, 40, 100);
        chkResolveOpen("..", 100, 40, 40, Long.MAX_VALUE);
        chkResolveOpen("..90", 100, 40, 40, 90);
        // A stated left endpoint is the reader's own decision and wins over the
        // position the open offered, in either direction.
        chkResolveOpen("10..", 100, 40, 10, Long.MAX_VALUE);
        chkResolveOpen("60..", 100, 40, 60, Long.MAX_VALUE);
        chkResolveOpen("eof..", 100, 40, 100, Long.MAX_VALUE);
        chkResolveOpen("50", 100, 40, 50, 51);
    }
}
