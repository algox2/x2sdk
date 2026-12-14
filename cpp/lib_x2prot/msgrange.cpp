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
// Target: lib_x2prot (lib) -- Library containing all X2 protocols
// Exceptions: yes
// Source: cpp/lib_x2prot/msgrange.cpp
//
// Parser, resolver, and stream-spec splitter for the @<range> syntax (`..`
// separator), and the path of a Kafka topic.  Shared by clients (x2read, x2cli) and the
// userproc bridge in lib_x2.  Grammar in txt/exe/x2read/README.md.

#include "include/algo.h"
#include "include/lib_x2prot.h"

// Split "stream@range" into NAME and RANGE.  Without '@', NAME = INPUT and RANGE
// is empty.  A trailing '@' gives an empty RANGE; callers treat it as malformed.
void lib_x2prot::SplitStreamSpec(algo::strptr input, algo::tempstr &name, algo::tempstr &range) {
    name = algo::Pathcomp(input, "@LL");
    range = algo::Pathcomp(input, "@LR");
}

// Decode IN, the text of a bracket in a key address, into OUT, and return false
// when it holds a malformed escape.  A key is bytes, and a bracket writes each
// byte as itself or as `%` and two hex digits, so `%5D` is a `]` and `%25` a
// `%`.  A `%` with nothing after it ends a prefix: it sets PREFIX and adds no
// byte.  A `%` followed by anything but two hex digits is malformed.
bool lib_x2prot::KeyDecodeMaybe(algo::strptr in, algo::cstring &out, bool &prefix) {
    bool ok = true;
    prefix = false;
    out = "";
    int i = 0;
    while (ok && i < ch_N(in)) {
        char c = in.elems[i];
        u8 hi = 0;
        u8 lo = 0;
        bool escape = c == '%' && i + 2 < ch_N(in) && algo::ParseHex1(u8(in.elems[i + 1]), hi) && algo::ParseHex1(u8(in.elems[i + 2]), lo);
        if (c != '%') {
            out << c;
            i++;
        } else if (i == ch_N(in) - 1) {
            prefix = true;
            i++;
        } else if (escape) {
            out << char(hi * 16 + lo);
            i += 3;
        } else {
            ok = false;
        }
    }
    return ok;
}

// Append KEY to OUT in the form a bracket of a key address holds it, the
// inverse of KeyDecodeMaybe: `%`, `]` and every control byte are written as
// `%` and two hex digits, and every other byte as itself.
void lib_x2prot::KeyEncode(algo::strptr key, algo::cstring &out) {
    for (int i = 0; i < ch_N(key); i++) {
        char c = key.elems[i];
        u8 b = u8(c);
        if (c == '%' || c == ']' || b < 0x20 || b == 0x7f) {
            out << '%';
            out << "0123456789ABCDEF"[b >> 4];
            out << "0123456789ABCDEF"[b & 15];
        } else {
            out << c;
        }
    }
}

// Return the first key past every key that starts with PREFIX, the end of the
// key range a prefix names, or an empty key, an open end, when no key follows
// them all.  Keys sort by their bytes, so the end is PREFIX with its trailing
// 0xff bytes dropped and its last byte raised by one.  An empty prefix, or one
// of 0xff bytes alone, starts every key to the last.
algo::tempstr lib_x2prot::KeyPrefixEnd(algo::strptr prefix) {
    int n = ch_N(prefix);
    while (n > 0 && u8(prefix.elems[n - 1]) == 0xff) {
        n--;
    }
    algo::tempstr ret;
    if (n > 0) {
        ret << ch_FirstN(prefix, n - 1);
        ret << char(u8(prefix.elems[n - 1]) + 1);
    }
    return ret;
}

// Return the longest prefix of LO that every key from LO up to HI, HI
// excluded, starts with: the key address that names every key of the range.
// An empty HI is an open end.  A prefix p covers the range when HI is at most
// KeyPrefixEnd(p), the first key past every key p starts, so the range a prefix
// read [p%] asks for gives p back, and a range of keys with nothing in common
// gives the empty prefix, every key of the index.
algo::tempstr lib_x2prot::KeyRangePrefix(algo::strptr lo, algo::strptr hi) {
    int n = ch_N(lo);
    bool covered = false;
    while (!covered) {
        algo::tempstr end(lib_x2prot::KeyPrefixEnd(algo::ch_FirstN(lo, n)));
        covered = n == 0 || ch_N(end) == 0 || (ch_N(hi) > 0 && !algo::strptr_Lt(end, hi));
        if (!covered) {
            n--;
        }
    }
    return algo::tempstr(algo::ch_FirstN(lo, n));
}

// Split SPEC, a stream address, into NAME, the path it names, RANGE, the
// position range after its `@`, and KEYSPEC, the keys it names, and return
// false when its key part is malformed.  The grammar is
//
//     <path>[@<range>]
//     <path>[@<range>][:<index>][<key>]
//     <path>[@<range>][:<index>][<prefix>%]
//     <path>[@<range>][:<index>][<beg>]..[<end>]
//     <path>[@<range>][:<index>][<key>|<prefix>%]@<histrange>
//
// The first of `@`, `:` and `[` ends a path, since a path name holds none of them
// (lib_x2::ReservedChar), and the first `:` or `[` ends a range.  A range ahead of a key part is the reader's own bound on how its read
// ends, as `@..eof` ends a watch once its snapshot has arrived.  A key runs to the
// first `]` after its `[`, so it may hold any character, `..` and `@` included,
// and a second bracket after `..` names the key past the range.  An empty bracket
// is an open bound.  An @ after one key names positions of that key's history, so
// `s[k]@-10..` is the key's last ten values and `s:index[5]@-10..` the last ten
// records of id 5.  An address with no bracket names no keys, and an index named
// with no bracket is malformed.
bool lib_x2prot::SplitKeyAddr(algo::strptr spec, algo::tempstr &name, algo::tempstr &range, x2::Keyspec &keyspec) {
    int end_path = ch_N(spec);
    for (int i = ch_N(spec) - 1; i >= 0; i--) {
        char c = spec.elems[i];
        if (c == '@' || c == ':' || c == '[') {
            end_path = i;
        }
    }
    name = ch_FirstN(spec, end_path);
    range = "";
    keyspec = x2::Keyspec();
    algo::strptr rest = ch_RestFrom(spec, end_path);
    bool ok = true;
    if (ch_First(rest) == '@') {
        int end_range = ch_N(rest);
        for (int i = ch_N(rest) - 1; i >= 1; i--) {
            if (rest.elems[i] == ':' || rest.elems[i] == '[') {
                end_range = i;
            }
        }
        range = ch_FirstN(ch_RestFrom(rest, 1), end_range - 1);
        rest = ch_RestFrom(rest, end_range);
    }
    if (ch_N(rest) > 0) {
        if (ch_First(rest) == ':') {
            int open = algo::FindChar(rest, '[');
            ok = open > 1;
            keyspec.index = ch_FirstN(ch_RestFrom(rest, 1), open - 1);
            rest = ok ? ch_RestFrom(rest, open) : algo::strptr();
        }
        int close = ok ? algo::FindChar(rest, ']') : -1;
        ok = ok && ch_First(rest) == '[' && close > 0;
        if (ok) {
            algo::strptr beg = ch_FirstN(ch_RestFrom(rest, 1), close - 1);
            keyspec.keyed = true;
            ok = lib_x2prot::KeyDecodeMaybe(beg, keyspec.beg, keyspec.prefix);
            rest = ch_RestFrom(rest, close + 1);
            keyspec.range = algo::StartsWithQ(rest, "..");
            keyspec.hist = !keyspec.range && ch_First(rest) == '@';
            keyspec.histrange = keyspec.hist ? ch_RestFrom(rest, 1) : algo::strptr();
            rest = keyspec.range ? ch_RestFrom(rest, 2) : keyspec.hist ? algo::strptr() : rest;
            ok = ok && !(keyspec.range && keyspec.prefix);
            keyspec.prefix = keyspec.prefix || (ch_N(beg) == 0 && !keyspec.range);
        }
        if (ok && ch_N(rest) > 0) {
            bool endprefix = false;
            close = algo::FindChar(rest, ']');
            ok = keyspec.range && ch_First(rest) == '[' && close == ch_N(rest) - 1;
            ok = ok && lib_x2prot::KeyDecodeMaybe(ch_FirstN(ch_RestFrom(rest, 1), close - 1), keyspec.end, endprefix);
            ok = ok && !endprefix;
        }
    }
    return ok;
}

// The address of PATH followed by the key part KEYSPEC states, the inverse of
// SplitKeyAddr: each key encoded (KeyEncode), a prefix closed by `%`, and the
// prefix of every key written `[]`.
algo::tempstr lib_x2prot::KeyAddrStr(algo::strptr path, x2::Keyspec &keyspec) {
    algo::tempstr ret;
    ret << path;
    if (ch_N(keyspec.index) > 0) {
        ret << ":" << keyspec.index;
    }
    if (keyspec.keyed) {
        ret << "[";
        lib_x2prot::KeyEncode(keyspec.beg, ret);
        ret << (keyspec.prefix && ch_N(keyspec.beg) > 0 ? "%]" : "]");
    }
    if (keyspec.range) {
        ret << "..";
    }
    if (keyspec.range && ch_N(keyspec.end) > 0) {
        ret << "[";
        lib_x2prot::KeyEncode(keyspec.end, ret);
        ret << "]";
    }
    if (keyspec.hist) {
        ret << "@" << keyspec.histrange;
    }
    return ret;
}

// Return the address of the keys of the stream PATH named by KEY: every key
// that starts with KEY when PREFIX is set, and KEY alone when it is clear, with
// KEY encoded (KeyAddrStr).  With FOLLOW the address follows those keys (`@..`),
// and without it reads each one's newest record once.
algo::tempstr lib_x2prot::MakeKeyAddr(algo::strptr path, algo::strptr key, bool prefix, bool follow) {
    x2::Keyspec keyspec;
    keyspec.keyed = true;
    keyspec.beg = key;
    keyspec.prefix = prefix;
    keyspec.hist = follow;
    keyspec.histrange = follow ? algo::strptr("..") : algo::strptr();
    return lib_x2prot::KeyAddrStr(path, keyspec);
}

// Turn KEYSPEC, a key address, into the key range a reader asks for.  One key
// is a range whose two ends are that key, which the committer reads by the
// index's own rule, cut to the index's width or taken as an id; the reader does
// not know which the index takes.  A prefix is the range from the prefix to the
// first key past every key it starts (KeyPrefixEnd), so the empty prefix is the
// open range of every key the index holds.  A key's history stays a read of
// that one key.  A follow keeps the prefix: the client sends it in
// x2.UGFollowKeyMsg with its prefix flag.
void lib_x2prot::KeyAddrRange(x2::Keyspec &keyspec) {
    bool point = keyspec.keyed && !keyspec.range && !keyspec.hist && !keyspec.prefix;
    bool prefix = keyspec.keyed && !keyspec.hist && keyspec.prefix;
    if (point) {
        keyspec.end = keyspec.beg;
    }
    if (prefix) {
        keyspec.end = lib_x2prot::KeyPrefixEnd(keyspec.beg);
        keyspec.prefix = false;
    }
    keyspec.range = keyspec.keyed && !keyspec.hist;
}

// Read IN, a decimal number, into OUT, and return whether IN holds one whose
// value is at most MAX.  IN holds digits alone, so an empty text, a sign, a
// space, a hex form or any byte after the digits makes it malformed, and so does
// a value past MAX.  A range names a position in decimal, and a reader that took
// `1x` as 1 or `1..2..3` as 1..2 would read a range nobody wrote.
static bool ReadDecimalMaybe(algo::strptr in, i64 max, i64 &out) {
    bool ok = ch_N(in) > 0;
    out = 0;
    for (int i = 0; ok && i < ch_N(in); i++) {
        char c = in.elems[i];
        i64 digit = c - '0';
        ok = c >= '0' && c <= '9' && out <= (max - digit) / 10;
        if (ok) {
            out = out * 10 + digit;
        }
    }
    return ok;
}

// Return A plus B, held at INT64_MAX or INT64_MIN where the sum would pass it.
// A position near either end of the i64 range, `inf` taken as one message or
// a base of INT64_MAX with an offset, then resolves to the end it reached.
static i64 AddClamp(i64 a, i64 b) {
    i64 ret = 0;
    if (b > 0 && a > INT64_MAX - b) {
        ret = INT64_MAX;
    } else if (b < 0 && a < INT64_MIN - b) {
        ret = INT64_MIN;
    } else {
        ret = a + b;
    }
    return ret;
}

// Parse IN, one endpoint of a position range, into OUT, and return whether IN
// is one.  The forms are
//    <integer>                 absolute, base=N, off=0
//    -<integer>                eof-relative shorthand: symbol=eof, off=-N
//    eof | inf                 symbol=eof/inf, base=0, off=0
//    eof('+'|'-')<integer>     symbol=eof, off=+/-N
//    inf('+'|'-')<integer>     rejected (inf does not take an offset)
//    <integer>('+'|'-')<integer>   symbol=abs, base=N, off=+/-M
// At most one '+' or '-' (after the optional leading '-' for the eof-shorthand).
// Return false on empty input, junk after the offset, or anything off-grammar.
bool lib_x2prot::Seqexpr_ParseStr(algo::strptr in, x2::Seqexpr &out) {
    bool ok = ch_N(in) > 0;
    out.symbol = x2_Seqexpr_symbol_abs;
    out.base = 0;
    out.off = 0;
    bool leading_neg = ok && in.elems[0] == '-';
    if (leading_neg) {
        i64 n = 0;
        ok = ReadDecimalMaybe(ch_RestFrom(in, 1), -i64(INT32_MIN), n);
        if (ok) {
            out.symbol = x2_Seqexpr_symbol_eof;
            out.off = i32(-n);
        }
    } else {
        // Find the operator splitting <prefix> [ ('+'|'-') <offset> ], scanning from
        // position 1 so a leading sign does not count.
        i32 op = -1;
        for (i32 i = 0; ok && i < ch_N(in); i++) {
            char c = in.elems[i];
            if (i > 0 && (c == '+' || c == '-')) {
                op = i;
                i = ch_N(in);  // loop predicate ends naturally
            }
        }
        algo::strptr prefix = op >= 0 ? ch_FirstN(in, op) : in;
        algo::strptr offstr = op >= 0 ? ch_RestFrom(in, op + 1) : algo::strptr();
        if (prefix == "eof") {
            out.symbol = x2_Seqexpr_symbol_eof;
        } else if (prefix == "inf") {
            out.symbol = x2_Seqexpr_symbol_inf;
        } else {
            i64 n = 0;
            ok = ok && ReadDecimalMaybe(prefix, INT64_MAX, n);
            if (ok) {
                out.symbol = x2_Seqexpr_symbol_abs;
                out.base = n;
            }
        }
        // Apply the offset if one was found.
        if (ok && op >= 0) {
            bool neg = in.elems[op] == '-';
            i64 off_n = 0;
            ok = ReadDecimalMaybe(offstr, neg ? -i64(INT32_MIN) : i64(INT32_MAX), off_n);
            ok = ok && out.symbol != x2_Seqexpr_symbol_inf;
            if (ok) {
                out.off = i32(neg ? -off_n : off_n);
            }
        }
    }
    return ok;
}

// Parse a Msgrange from IN.  Grammar:
//    ""              -> whole stream, [open, eof)
//    <seq>           -> single message @seq
//    <seq>..         -> [seq, inf), follow
//    ..<seq>         -> [open, seq)
//    <seq>..<seq>    -> [a, b)
// A missing left endpoint is the `open` symbol, which resolves to the position the
// open answered with: zero for an ordinary open, the checkpoint's position for a
// reference open.
// The single-dash form `A-B` is no range: it parses as a Seqexpr with a negative
// offset, so `A-B` means seq A-B (eof-relative), not the interval [A,B).
bool lib_x2prot::Msgrange_ParseStr(algo::strptr in, x2::Msgrange &out) {
    out.beg.symbol = x2_Seqexpr_symbol_open;
    out.beg.base = 0;
    out.beg.off = 0;
    out.end.symbol = x2_Seqexpr_symbol_abs;
    out.end.base = 0;
    out.end.off = 0;
    out.follow = false;
    out.single = false;
    bool ok = true;
    if (ch_N(in) == 0) {
        // empty range == [open, eof); leave defaults, set end=eof.
        out.end.symbol = x2_Seqexpr_symbol_eof;
    } else {
        // Find ".." separator.
        i32 sep = -1;
        for (i32 i = 0; i + 1 < ch_N(in); i++) {
            if (in.elems[i] == '.' && in.elems[i + 1] == '.') {
                sep = i;
                i = ch_N(in);
            }
        }
        if (sep < 0) {
            // single-message form
            ok = Seqexpr_ParseStr(in, out.beg);
            out.single = ok;
        } else {
            algo::strptr left = ch_FirstN(in, sep);
            algo::strptr right = ch_RestFrom(in, sep + 2);
            // Left endpoint
            if (ch_N(left) > 0) {
                ok = Seqexpr_ParseStr(left, out.beg);
            }
            // Right endpoint.  Empty or "inf" == open upper (follow); "inf" is kept as a
            // synonym for -end:inf cmdlines.
            if (!ok) {
                // upstream parse error; nothing to do
            } else if (ch_N(right) == 0) {
                out.follow = true;
                out.end.symbol = x2_Seqexpr_symbol_inf;
            } else {
                ok = Seqexpr_ParseStr(right, out.end);
                out.follow = ok && out.end.symbol == x2_Seqexpr_symbol_inf;
            }
        }
    }
    return ok;
}

// Resolve a Seqexpr against CURRENT_EOF and OPEN_BEG.  inf -> INT64_MAX;
// eof+/-off -> current_eof + off; open+/-off -> open_beg + off.  The Msgrange
// resolver clamps, since clamping depends on which endpoint.
static i64 ResolveSeqexpr(const x2::Seqexpr &e, i64 current_eof, i64 open_beg) {
    i64 ret = 0;
    if (e.symbol == x2_Seqexpr_symbol_abs) {
        ret = AddClamp(e.base, e.off);
    } else if (e.symbol == x2_Seqexpr_symbol_eof) {
        ret = AddClamp(current_eof, e.off);
    } else if (e.symbol == x2_Seqexpr_symbol_open) {
        ret = AddClamp(open_beg, e.off);
    } else {
        ret = INT64_MAX;
    }
    return ret;
}

// Resolve R's symbolic endpoints to absolute seqs given CURRENT_EOF, the stream's
// current end, and OPEN_BEG, the position the matching open says to start at.
// OPEN_BEG makes a resume work through the same range grammar as every read.  A
// reader that names a group's reference (`/cut/x/cut^`) states no left endpoint,
// because the checkpoint states it and the open-ack carries the component's
// position per stream.  So an unstated left endpoint resolves to OPEN_BEG, and an
// ordinary open, which answers zero, resolves it to the start of the stream.
// Negatives clamp to 0.  Single-seq form has end = beg+1.  Follow ranges leave end
// at INT64_MAX: no upper bound.
void lib_x2prot::Msgrange_Resolve(const x2::Msgrange &r, i64 current_eof, i64 open_beg, i64 &beg_seq, i64 &end_seq) {
    beg_seq = ResolveSeqexpr(r.beg, current_eof, open_beg);
    if (beg_seq < 0) {
        beg_seq = 0;
    }
    if (r.single) {
        end_seq = AddClamp(beg_seq, 1);
    } else if (r.follow) {
        end_seq = INT64_MAX;
    } else {
        end_seq = ResolveSeqexpr(r.end, current_eof, open_beg);
        if (end_seq < 0) {
            end_seq = 0;
        }
    }
}

// TRUE when KEYSPEC follows its key or prefix: its window after the key part is
// `..`, open at both ends, as in `s[k]@..` and `s[p%]@..`.  A follow reads each
// key's newest value and then each newer value as it lands, and never ends.
// Every other window reads the key's history once: `s[k]@-10..` its last ten
// values, `s[k]@..eof` every value it holds.
bool lib_x2prot::KeyFollowQ(x2::Keyspec &keyspec) {
    x2::Msgrange range;
    return keyspec.hist && lib_x2prot::Msgrange_ParseStr(keyspec.histrange, range) && range.follow
        && range.beg.symbol == x2_Seqexpr_symbol_open;
}

// Set LASTN, START and END to the window of a key's history that RANGE names,
// in the form an index-record read takes them, and return whether RANGE names
// one: the newest LASTN entries, or the whole history when it is 0, from index
// seq START on and before END, or to the end when END is 0.  An empty RANGE is
// every value; `N` is the one at N, `N..M` those from N up to M, `..M` those
// before M, `-N..` and `eof-N..` the newest N, and `eof-1` the newest.  A range
// whose end the history's own eof decides elsewhere, such as `eof-5..eof-2`,
// needs the eof the reader does not have, and is refused, as is one that
// follows the history past its end.  A window `N..M` whose end is at or before its
// start names nothing, and is refused too: an end of 0 would otherwise read as
// the open end it means on the wire, so `@..0` would read every value.
bool lib_x2prot::KeyHistWindowMaybe(algo::strptr range, u64 &lastn, u64 &start, u64 &end) {
    x2::Msgrange r;
    bool ok = ch_N(range) == 0 || lib_x2prot::Msgrange_ParseStr(range, r);
    bool beg_abs = r.beg.symbol == x2_Seqexpr_symbol_abs;
    bool beg_eof = r.beg.symbol == x2_Seqexpr_symbol_eof;
    bool beg_open = r.beg.symbol == x2_Seqexpr_symbol_open;
    bool end_abs = r.end.symbol == x2_Seqexpr_symbol_abs;
    bool end_open = r.end.symbol == x2_Seqexpr_symbol_inf || (r.end.symbol == x2_Seqexpr_symbol_eof && r.end.off == 0);
    i64 beg_abs_seq = i64_Max(0, AddClamp(r.beg.base, r.beg.off));
    lastn = 0;
    start = 0;
    end = 0;
    if (!ok || ch_N(range) == 0) {
        // malformed, or every value
    } else if (r.single && beg_abs) {
        start = u64(beg_abs_seq);
        end = u64(AddClamp(beg_abs_seq, 1));
    } else if (r.single && beg_eof) {
        ok = r.beg.off == -1;
        lastn = ok ? 1 : 0;
    } else if (r.single) {
        ok = false;
    } else if (beg_eof) {
        ok = r.beg.off < 0 && end_open;
        lastn = ok ? u64(-i64(r.beg.off)) : 0;
    } else if (beg_abs || beg_open) {
        start = beg_abs ? u64(beg_abs_seq) : 0;
        end = end_abs ? u64(i64_Max(0, AddClamp(r.end.base, r.end.off))) : 0;
        ok = end_open || (end_abs && end > start);
    } else {
        ok = false;
    }
    return ok;
}

// Set TIME to the time TEXT names, YYYY-MM-DDTHH:MM:SSZ, or to 0 when TEXT is
// empty, and return whether it names one.  TEXT must print back as itself, so
// out-of-range fields are refused, as is the epoch, an open end on the wire.
static bool KeyTimeMaybe(algo::strptr text, algo::UnTime &time) {
    time = algo::UnTime();
    bool ok = algo::UnTime_ReadStrptrMaybe(time, text) && time.value != 0;
    tempstr norm;
    algo::TimeStruct_Print(algo::GetGMTimeStruct(time), norm, "%Y-%m-%dT%H:%M:%SZ");
    return ch_N(text) == 0 || (ok && norm == text);
}

// Set TBEG and TEND to the time window of a key's history that RANGE names,
// `<time>..<time>` such as 2026-11-05T18:00:00Z..2026-11-05T19:00:00Z, and
// return whether RANGE names one.  An empty end leaves it open, as 0, and a
// window that ends at or before it starts names nothing.
bool lib_x2prot::KeyTimeWindowMaybe(algo::strptr range, algo::UnTime &tbeg, algo::UnTime &tend) {
    tbeg = algo::UnTime();
    tend = algo::UnTime();
    int dots = algo::FindStr(range, "..");
    bool ok = dots >= 0;
    ok = ok && KeyTimeMaybe(algo::ch_FirstN(range, u64(dots)), tbeg);
    ok = ok && KeyTimeMaybe(algo::ch_RestFrom(range, u64(dots + 2)), tend);
    return ok && (tend.value == 0 || tbeg.value < tend.value);
}

// Return the path of the Kafka topic NAME, the entry /topic/NAME that holds its stream or
// its part-N streams.
tempstr lib_x2prot::TopicPath(algo::strptr name) {
    return tempstr() << "/topic/" << name;
}

// Return the name of the topic whose entry PATH is, exactly one component under /topic
// ("/topic/blah" -> "blah"); empty for "/topic" and for a deeper path.
tempstr lib_x2prot::TopicName(algo::strptr path) {
    tempstr ret;
    tempstr pfx(lib_x2prot::TopicPath(""));
    if (ch_N(path) > ch_N(pfx) && algo::StartsWithQ(path, pfx)) {
        algo::strptr rest = ch_RestFrom(path, ch_N(pfx));
        if (algo::FindChar(rest, '/') < 0) {
            ret = rest;
        }
    }
    return ret;
}
