// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: algo_lib (lib) -- Support library for all executables
// Exceptions: NO
// Source: cpp/lib/algo/string.cpp -- cstring functions
//

#include "include/algo.h"
#include <charconv>

// Return a slice of S selected by EXPR, a sequence of three-character steps.
// Each step names a separator, its occurrence, and the side to return (L or R).
// L finds the first separator from the left; R finds the first from the right.
// A digit from 2 through 9 finds that occurrence from the left.
// A missing occurrence lies at the far end in the search direction.
// Each step searches the slice left by the preceding step.
// Pathcomp("a.b.c.d", ".LR.LL") returns "b".
// Pathcomp("abcxdefxghi", "x2L") returns "abcxdef".
// Pathcomp("abcd", ".LL") returns "abcd"; Pathcomp("abcd", ".LR") returns "".
// Chain the steps in one EXPR (Pathcomp(s, "|LR|LR")) rather than nesting calls.
strptr algo::Pathcomp(strptr s, strptr expr) {
    int start = 0;
    int end = s.n_elems;
    for (int i = 0; i <= elems_N(expr) - 3; i += 3) {
        char c = expr[i];
        char direction = expr[i + 1];
        bool reverse = direction == 'R';
        int remaining = direction >= '2' && direction <= '9' ? direction - '0' : 1;
        int idx = reverse ? end : start;
        while (remaining > 0 && (reverse ? idx > start : idx < end)) {
            remaining -= s[reverse ? idx - 1 : idx] == c;
            idx += reverse ? -1 : 1;
        }
        bool match = remaining == 0;
        if (expr[i + 2] == 'R') {
            start = idx + (reverse && match);
        } else {
            end = idx - (!reverse && match);
        }
    }
    return strptr(s.elems + start, end - start);
}

// Check whether Pathcomp expression PATHCOMP refers to the leftmost part of the key
// (the third character of each step is 'L').
bool algo::LeftPathcompQ(algo::strptr pathcomp) {
    bool ret=true;
    for (int i=0; i<pathcomp.n_elems; i+=3) {
        if (i+2<pathcomp.n_elems && pathcomp.elems[i+2]!='L') {
            ret=false;
            break;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Append a NUL to RHS and return the C string.  The caller ensures there is no NUL in
// the middle.  cstring is length-based and normally not null terminated, so pass it
// through this to C library functions or the OS.
char *algo::Zeroterm(cstring &rhs) {
    ch_Reserve(rhs, 1);
    rhs.ch_elems[rhs.ch_n]=0;
    return rhs.ch_elems;
}

// Same for tempstr: some_unix_call(Zeroterm(tempstr(some_strptr)))
char *algo::Zeroterm(const tempstr &rhs) {
    return algo::Zeroterm(static_cast<cstring&>(const_cast<tempstr&>(rhs)));
}

// -----------------------------------------------------------------------------

// Construct an ssim filename from a key: SsimFname("data", "abcd") -> data/abcd.ssim;
// SsimFname("data/", "abcd.ef") -> data/abcd/ef.ssim
tempstr algo::SsimFname(strptr root, strptr rel) {
    tempstr s;
    s << rel;
    Replace(s, ".", "/");

    tempstr ret;
    ret << root;
    ret << MaybeDirSep;
    ret << s;
    ret << ".ssim";
    return ret;
}

// -----------------------------------------------------------------------------

// Extract the namespace name from "ns.name"; same as Pathcomp(s,".LL").
strptr algo::GetNs(strptr s) {
    i32_Range R = TFind(s, '.');
    strptr ret = FirstN(s, R.beg);
    if (R.end == R.beg) ret = strptr();
    return ret;
}

// -----------------------------------------------------------------------------

// Return IDENT without its NS_NAME. prefix when it has one; an empty NS_NAME removes
// any dotted prefix.  StripNs("abc", "abc.def") -> "def"; ("abc", "def.ghi") -> "def.ghi".
strptr algo::StripNs(strptr ns_name, strptr ident) {
    i32_Range R = TRevFind(ident, '.');
    if (!elems_N(ns_name) || FirstN(ident, R.beg) == ns_name) {
        ident = RestFrom(ident, R.end);
    }
    return ident;
}

// -----------------------------------------------------------------------------

// Echoes the MySQL function.  Treat STR as tokens separated by C and return tokens
// 1..IDX; a negative IDX scans from the right.  Indexes are 1-based.
// SubstringIndex("a.b.c", '.', 2) -> "a.b"; ('.', -2) -> "b.c"; ('.', 4) -> "a.b.c"
strptr algo::SubstringIndex(strptr str, char c, i64 idx) {
    i64 start = 0;
    i64 end = elems_N(str);
    if (idx < 0) {
        i64 j = end;
        while (j > 0) {
            idx += str[j-1] == c;
            if (idx==0) break;
            j--;
        }
        start = j;
    } else {
        i64 j = 0;
        while (j < end) {
            idx -= str[j] == c;
            if (idx==0) break;
            j++;
        }
        end = j;
    }
    return strptr(str.elems + start, end - start);
}

// -----------------------------------------------------------------------------

static int NoCaseStrCmp(const char *A ,const char *B, size_t count) {
    int f,l;
    if ( count ){
        do {
            f = *A++;
            if (f >= 'A' && f <= 'Z') {
                f -= 'A' - 'a';
            }
            l = *B++;
            if (l >= 'A' && l <= 'Z') {
                l -= 'A' - 'a';
            }
        } while (--count && f && (f == l));
        return( f - l );
    }
    return( 0 );
}

// Find the first occurrence of T in S at or after FROM and return its index, or -1
// when T is absent or empty.  The case-sensitive search uses memchr on T's first
// character to skip positions where T cannot begin, which are most of them in
// ordinary text.
i64 algo::FindFrom(strptr s, strptr t, i64 from, bool case_sensitive) {
    u64 n = elems_N(t);
    i64 ret = -1;
    i64 lim = s.n_elems - n + 1;
    if (n <= (u64)s.n_elems && n) {
        i64 i = from;
        while (i < lim && ret == -1) {
            if (case_sensitive) {
                const char *at = (const char*)memchr(s.elems+i, t.elems[0], lim-i);
                if (at) {
                    i = at - s.elems;
                    ret = memcmp(s.elems+i, t.elems, n)==0 ? i : -1;
                    i++;
                } else {
                    i = lim;
                }
            } else {
                ret = CompareNoCase(strptr(s.elems+i,n), strptr(t.elems, n))==0 ? i : -1;
                i++;
            }
        }
    }
    return ret;
}

i64 algo::FindFrom(strptr s, strptr t, i64 from) {
    return algo::FindFrom(s,t,from,true);
}

i64 algo::FindFrom(strptr s, char c, i64 from) {
    i64 start = from < 0 ? 0 : from;
    const char *hit = start < s.n_elems ? (const char*)memchr(s.elems + start, c, size_t(s.n_elems - start)) : NULL;
    return hit ? i64(hit - s.elems) : -1;
}

// Search left to right; return the index of the match, or -1.
int algo::FindChar(strptr lhs, char c) {
    return FindFrom(lhs, c,    0);
}

int algo::FindStr(strptr lhs, strptr t, bool case_sensitive) {
    return FindFrom(lhs, t,    0, case_sensitive);
}

int algo::FindStr(strptr lhs, strptr t) {
    return FindFrom(lhs, t, 0, true);
}

static inline int GetCharNum(strptr s, int &i) {
    int c = s[i];
    if (c >= 'A' && c<= 'Z') {
        i++;
        return c + int('a') - 'A';
    }
    if (unsigned(c-'0')<10) {
        c=c-'0';
        i++;
        while (i<elems_N(s) && unsigned(s[i]-'0')<10) {
            c=c*10+s[i]-'0';
            i++;
        }
    }
    i++;
    return c;
}

int algo::CompareNoCase(strptr lhs, strptr s) {
    if (int result=NoCaseStrCmp(lhs.elems,s.elems,i64_Min(lhs.n_elems,s.n_elems))) {
        return result;
    }
    return lhs.n_elems-s.n_elems;
}

// Check strings for equality, optionally in a case-insensitive way
bool algo::StrEqual(strptr a, strptr b, bool case_sens) {
    if (case_sens) {
        return strptr_Eq(a,b);
    } else {
        if (a.n_elems!=b.n_elems) {
            return false;
        }
        return NoCaseStrCmp(a.elems,b.elems,a.n_elems)==0;
    }
}

bool algo::StartsWithQ(strptr s, strptr sstr, bool case_sensitive DFLTVAL(true)) {
    return StrEqual(FirstN(s,elems_N(sstr)), sstr, case_sensitive);
}

bool algo::EndsWithQ(strptr s, strptr sstr) {
    return LastN(s,elems_N(sstr)) == sstr;
}

// True if TEXT contains IDENT as a whole identifier, delimited by a non-identifier
// character or the string edge.  A raw substring search would match w inside new().
bool algo::ContainsIdentQ(strptr text, strptr ident) {
    // After a rejected match, resume past its interior only when every char of IDENT is
    // an identifier char; otherwise a passing occurrence can hide inside it (ident "a-a"
    // in "xa-a-a"), so resume one char past the match start.
    bool skipable = true;
    frep_(i,ident.n_elems) {
        skipable = skipable && algo_lib::IdentCharQ(ident[i]);
    }
    bool found = false;
    int off = 0;
    while (!found && ident.n_elems > 0 && off < text.n_elems) {
        int pos = FindStr(RestFrom(text, off), ident, true);
        if (pos == -1) {
            off = text.n_elems;
        } else {
            int start = off + pos;
            int end = start + ident.n_elems;
            bool left_ok = start == 0 || !algo_lib::IdentCharQ(text.elems[start-1]);
            bool right_ok = end == text.n_elems || !algo_lib::IdentCharQ(text.elems[end]);
            found = left_ok && right_ok;
            off = skipable ? end : start + 1;
        }
    }
    return found;
}

// Return the length of the raw string literal delimiter beginning at POS in TEXT, the
// offset past the R" that opens one, or -1 when no raw string begins there.  The
// delimiter runs to the parenthesis opening the payload, at most 16 characters, none a
// space, parenthesis, backslash or quote.  An R ending a longer name before an
// ordinary literal (gR"x") opens no raw string, and -1 sends the scan on to read the
// ordinary literal.
static i64 RawDelimN(strptr text, i64 pos) {
    i64 ret = -1;
    i64 n = text.n_elems;
    i64 i = pos;
    bool bad = false;
    while (!bad && ret == -1 && i < n && i - pos <= 16) {
        char c = text.elems[i];
        if (c == '(') {
            ret = i - pos;
        } else if (c == ' ' || c == ')' || c == '\\' || c == '"' || c == '\n') {
            bad = true;
        } else {
            i++;
        }
    }
    return ret;
}

// Return the offset past the C++ string literal, character literal or comment
// beginning at POS in TEXT, or POS when none begins there.
// A field default reaches the generators as arbitrary user text, where sizeof("parent")
// or /* parent */ declare no variable.  Those spans are content, and a scan reading
// them as identifier occurrences reports references the compiler never sees.  Each
// span ends at its own terminator: the matching quote, the newline, the closing
// delimiter.  A backslash in a literal consumes the next character, so '\'' does not
// end early.  A raw string ends only at the parenthesis and delimiter matching its
// opening, so the quote in R"(a "b" c)" is payload.  An unterminated span runs to the
// end of the text.
static i64 SkipNoncode(strptr text, i64 pos) {
    i64 ret = pos;
    i64 n = text.n_elems;
    char c = text.elems[pos];
    char c2 = pos+1 < n ? text.elems[pos+1] : '\0';
    i64 delim_n = c == 'R' && c2 == '"' ? RawDelimN(text, pos+2) : -1;
    if (delim_n >= 0) {
        tempstr close;
        close << ")" << FirstN(RestFrom(text,pos+2), delim_n) << "\"";
        i64 body = pos+3+delim_n;
        int rel = FindStr(RestFrom(text,body), close, true);
        ret = rel == -1 ? n : body + rel + ch_N(close);
    } else if (c == '"' || c == '\'') {
        i64 i = pos+1;
        while (i < n && text.elems[i] != c) {
            i += text.elems[i] == '\\' ? 2 : 1;
        }
        ret = i < n ? i+1 : n;
    } else if (c == '/' && c2 == '/') {
        i64 i = pos+2;
        while (i < n && text.elems[i] != '\n') {
            i++;
        }
        ret = i;
    } else if (c == '/' && c2 == '*') {
        i64 i = pos+2;
        while (i+1 < n && !(text.elems[i] == '*' && text.elems[i+1] == '/')) {
            i++;
        }
        ret = i+1 < n ? i+2 : n;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Replace every whole-identifier occurrence of IDENT in STR with TO and return the
// count.  STR is read as C++ source, so an occurrence counts when it is delimited by
// non-identifier characters or the string edge (substituting *this in
// "*thisvalue + ssizeof(*this)" must not rewrite the head of *thisvalue) and lies in
// code, not in a string literal (ordinary or raw), character literal or comment, which
// are copied through untouched.
// A rejected occurrence does not advance the scan past its interior, because an IDENT
// containing a non-identifier character can hide a passing occurrence (ident "a-a" in
// "xa-a-a").  Spans are located by delimiters, not by tokenizing, so a quote that
// delimits no span, such as the digit separator in 1'000'000, skips the text behind it.
// Unittest algo_lib.ReplaceIdent holds the recognized spans.
int algo::ReplaceIdent(cstring &str, strptr ident, strptr to) {
    strptr text = ch_Getary(str);
    cstring out;
    i64 base = 0;
    i64 scan = 0;
    i64 nrep = 0;
    while (elems_N(ident) > 0 && scan < text.n_elems) {
        i64 skip = SkipNoncode(text, scan);
        if (skip > scan) {
            scan = skip;
        } else {
            i64 end = scan + elems_N(ident);
            bool fit_ok = StrEqual(FirstN(RestFrom(text,scan), elems_N(ident)), ident, true);
            bool left_ok = scan == 0 || !algo_lib::IdentCharQ(text.elems[scan-1]);
            bool right_ok = end >= text.n_elems || !algo_lib::IdentCharQ(text.elems[end]);
            if (fit_ok && left_ok && right_ok) {
                out << ch_GetRegion(str,base,scan-base);
                out << to;
                nrep++;
                base = end;
                scan = end;
            } else {
                scan++;
            }
        }
    }
    out << ch_RestFrom(str,base);
    TSwap(str,out);
    return nrep;
}

// -----------------------------------------------------------------------------

void algo::MakeLower(strptr s) {
    frep_(i,elems_N(s)) {
        s[i]=ToLower(s[i]);
    }
}

void algo::MakeUpper(strptr s) {
    frep_(i,elems_N(s)) {
        s[i]=ToUpper(s[i]);
    }
}

// -----------------------------------------------------------------------------
// two-pass: compute column widths on the first pass, print on the second; a line with
// no separator prints as-is
static void TabulateLine(algo_lib::Tabulate &frame,strptr line, strptr sep, strptr fmt, int colspace, int pass) {
    int start = 0;
    int pos   = 0;
    int col   = 0;
    do {
        pos = FindFrom(line,sep,pos,true);
        if (start == 0 && pos == -1) {
            break;// no separators found.
        }
        // a hint that Find should return elems_N(line) and not -1
        if (pos==-1) {
            pos=elems_N(line);
        }
        int width = pos - start;
        if (pass == 0) {
            if (col+1 > width_N(frame)) {
                Fill(width_AllocN(frame, col+1-width_N(frame)), 0);
            }
            width_qFind(frame, col) = i32_Max(width_qFind(frame, col), width);
        } else {
            char s    = fmt[i32_Min(col, elems_N(fmt)-1)];
            algo_TextJustEnum just(s=='r' ? algo_TextJust_j_right
                                   : s=='c' ? algo_TextJust_j_center : algo_TextJust_j_left);
            algo::strptr_PrintAligned(qGetRegion(line, start, pos-start), frame.temp, width_qFind(frame, col), just, ' ');
            char_PrintNTimes(' ', frame.temp,  colspace);
        }
        col++;
        pos   += elems_N(sep);
        start  = pos;
    } while (pos < elems_N(line));
    if (pass == 1) {
        frame.temp << RestFrom(line, start);
        // trim whitespace at the end of the last column (test for ' ', not WhiteCharQ, so two
        // lines do not merge)
        while (ch_N(frame.temp) && ch_qLast(frame.temp) == ' ') {
            frame.temp.ch_n--;
        }
        frame.temp << eol;
    }
}

// -----------------------------------------------------------------------------

// Align the columns of IN, split at SEP line by line: compute column widths, then
// expand each column to its width with COLSPACE characters between.  FMT gives each
// column's alignment as 'l', 'c' or 'r' (default 'l').
// Tabulated("aa\tcc\tbb\nasdfasdf\t\tyy", "\t", "rl", 2) ->
//       aa  cc  bb
// asdfasdf      yy
tempstr algo::Tabulated(strptr in, strptr sep, strptr fmt, int colspace) {
    algo_lib::Tabulate frame;
    rep_(pass,2) {
        algo::StringIter iter(in);
        while (!iter.EofQ()) {
            strptr line  = GetLine(iter);
            TabulateLine(frame,line,sep,fmt,colspace,pass);
        }
    }
    tempstr ret;
    ret << frame.temp;
    return ret;
}

// -----------------------------------------------------------------------------

tempstr algo::Tabulated(strptr in, strptr sep) {
    return algo::Tabulated(in,sep,"l",2);
}

// -----------------------------------------------------------------------------

// Decode into RESULT the character in the u32 STR of up to 4 characters (LSB first)
// and return the number of characters read.  Supports \a, \b, \f, \n, \r, \t, \v, \',
// \", \\, \?, octal (\OOO) and hex (\xHH).
// LEN is the number of characters STR holds; with LEN 0 the call reads none
// and returns 0, so a caller at the end of its input stops.
int algo::UnescapeC(u32 str, int len, u8 &result) {
    u32 lo = (str & 0xff);
    int ret = 1;
    result = 0;
    if (len < 1) {
        ret = 0;
    } else if (lo == 'x' || lo == 'X') {
        u32 i = ParseHex2(str>>8,len-1,result);
        ret = i ? i+1 : 0;
    } else if (lo >= '0' && lo <= '7') {
        ret = ParseOct3(str,len,result);
    } else {
        switch(lo) {
        case 'a'  : result = '\a'; break;
        case 'b'  : result = '\b'; break;
        case 'f'  : result = '\f'; break;
        case 'n'  : result = '\n'; break;
        case 'r'  : result = '\r'; break;
        case 't'  : result = '\t'; break;
        case 'v'  : result = '\v'; break;
        case '\'' : result = '\''; break;
        case '"'  : result = '"';  break;
        case '\\' : result = '\\'; break;
        case '?'  : result = '?';  break;
        default   : result = (u8)lo;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

int algo::Replace(cstring &str, const strptr& from, const strptr& to, bool case_sensitive DFLTVAL(true), bool preserve_case DFLTVAL(true)) {
    if (!elems_N(from)) {
        return 0;
    }
    cstring out;
    i64 base=0;
    i64 nrep=0;
    i64 idx;
    if (case_sensitive || !elems_N(to)) {
        preserve_case=false;
    }
    while ((idx = FindFrom(str,from,base,case_sensitive))!=-1) {
        nrep++;
        out << ch_GetRegion(str,base,idx-base);
        if (preserve_case) {
            strptr_PrintCopyCase(ch_GetRegion(str,idx,elems_N(from)), out, to);
        } else {
            out << to;
        }
        base=idx + elems_N(from);
    }
    out << ch_RestFrom(str,base);
    TSwap(str,out);
    return nrep;
}

// -----------------------------------------------------------------------------

// Replace in S each character found in FROM with the corresponding one in TO:
// Translate("aabcd", "bd", "xy") -> "aaxcy"
void algo::Translate(strptr s, strptr from, strptr to) {
    from = FirstN(from,u64_Min(from.n_elems,to.n_elems));// avoid out of bounds access on 'to'
    frep_(i,elems_N(s)) {
        i64 idx = Find(from,s[i]);
        if (idx !=-1) s[i] = to[idx];
    }
}

// Read TEXT into a tuple, substitute variables in its key-value pairs, and return the
// tuple written back as a string.
tempstr algo_lib::Tuple_Subst(algo_lib::Replscope &R, strptr text) {
    Tuple tuple;
    (void)Tuple_ReadStrptrMaybe(tuple,text);
    tempstr str;
    ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
        str        = Subst(R, attr.name);
        attr.name  = str;
        str        = Subst(R, attr.value);
        attr.value = str;
    }ind_end;
    tempstr ret;
    Tuple_Print(tuple, ret);
    return ret;
}

algo::tempstr::tempstr() {
#ifdef WIN32
    // algo_lib is single-threaded, so the tempstr() cache is unusable on Windows
#else
    int n = algo_lib::_db.n_temp;
    if (n > 0) {
        n--;
        cstring &str   = algo_lib::temp_strings_qFind(n);
        algo_lib::_db.n_temp = n;
        ch_elems          = str.ch_elems;
        ch_n        = str.ch_n;
        ch_max      = str.ch_max;
        str.ch_elems      = NULL;
        str.ch_n    = 0;
        str.ch_max  = 0;
    }
#endif
}

algo::tempstr::~tempstr() {
#ifdef WIN32
    // algo_lib is single-threaded, so the tempstr() cache is unusable on Windows
#else
    i32        n   = algo_lib::_db.n_temp;
    if (n < algo_lib::temp_strings_N()) {
        cstring   &str = algo_lib::temp_strings_qFind(n);
        // temp strings sitting in the free pool are empty.
        n++;
        algo_lib::_db.n_temp = n;
        str.ch_elems = ch_elems;
        str.ch_n     = 0;
        str.ch_max   = ch_max;
        ch_elems     = NULL;
        ch_n         = 0;
        ch_max       = 0;
    }
#endif
}

// Return the run of characters up to the next SEP or the end, and skip the SEP
// characters that follow: sep="|", "a||b|" -> "a", rest "b|"; "|x" -> "", rest "x".
strptr algo::GetTokenChar(algo::StringIter &S, char sep) {
    int from = S.index;
    int to   = from;
    int lim  = elems_N(S.expr);
    while (to < lim && !(S.expr[to] == sep)) to++;
    int end  = to;
    lim      = i32_Min(lim, to + 1);
    while (end < lim && (S.expr[end] == sep)) end++;
    S.index  = end;
    return qGetRegion(S.expr, from, to-from);
}

static inline algo::strptr _GetWordCharf(algo::StringIter &iter, bool (*sep)(u32)) {
    int from = iter.index;
    int lim  = elems_N(iter.expr);
    while (from < lim && sep(iter.expr[from])) from++;
    int to   = from;
    while (to < lim && !sep(iter.expr[to])) to++;
    iter.index  = to;
    return qGetRegion(iter.expr, from, to-from);
}

// Skip leading characters matching SEP and return the run up to the next SEP or EOF,
// without skipping trailing separators.
strptr algo::GetWordCharf(algo::StringIter &iter, bool (*sep)(u32) DFLTVAL(algo_lib::WhiteCharQ)) {
    return _GetWordCharf(iter,sep);
}

// Skip leading whitespace in STR and return the next word.
strptr algo::GetTypeTag(strptr str) {
    algo::StringIter iter(str);
    iter.Ws();
    return _GetWordCharf(iter,algo_lib::WhiteCharQ);
}

// -----------------------------------------------------------------------------

// Works with: u32, u64, u128
template <class T> static algo::NumParseFlags TParseNumber(algo::StringIter &S, T &result) {
    strptr expr = S.expr;
    int index = S.index;
    algo::NumParseFlags flags = algo_NumParseFlags_ok;
    T num=0;
    char c;
    do {
        if (index == elems_N(expr)) {
            return algo_NumParseFlags_err;
        }
        c = expr[index];
        index++;
        if (algo_lib::WhiteCharQ(c) || c=='+') {
        } else if (c=='-') {
            flags = algo_NumParseFlagsEnum(flags | algo_NumParseFlags_neg);
        } else if (algo_lib::DigitCharQ(c)) {
            break;
        } else {
            return algo_NumParseFlags_err;
        }
    } while (true);
    num = c-'0';
    if (index==elems_N(expr)) {
        result=num;
        S.index=index;
        return flags;
    }
    c = expr[index];
    T prev = num;
    u32 overflow = 0;
    if (c == 'x' || c == 'X') {
        index++;
        if (index == elems_N(expr)) {
            return algo_NumParseFlags_err;
        }
        for (; index < elems_N(expr); index++) {
            c = expr[index];
            u8 val;
            if (!algo::ParseHex1(c, val)) {
                break;
            }
            prev = num;
            num = num*16 + val;
            overflow |= num<prev;
        }
    } else {
        for (; index < elems_N(expr); index++) {
            c = expr[index];
            if (!algo_lib::DigitCharQ(c)) {
                break;
            }
            prev = num;
            num = num*10 + (c-'0');
            overflow |= num<prev;
        }
    }
    if (overflow) {
        flags = algo_NumParseFlagsEnum(flags | algo_NumParseFlags_overflow);
    }
    result = num;
    S.index = index;
    return flags;
}


bool algo::TryParseI32(algo::StringIter &iter, i32 &result) {
    u32 v;
    algo::NumParseFlags flags = TParseNumber<u32>(iter, v);
    if (flags & algo_NumParseFlags_err) {
        return false;
    }
    // The negative two's-complement range is one larger: with the sign bit set, allow
    // magnitude up to INT32_MAX+1 so INT32_MIN parses.
    bool neg = (flags & algo_NumParseFlags_neg) != 0;
    u32 max = u32(INT32_MAX) + u32(neg);
    if ((v > max) | (flags & algo_NumParseFlags_overflow)) {
        v = max;
    }
    if (neg) {
        v = -v;
    }
    result = i32(v);
    return true;
}

bool algo::TryParseI64(algo::StringIter &iter, i64 &result) {
    u64 v;
    algo::NumParseFlags flags = TParseNumber<u64>(iter, v);
    if (flags & algo_NumParseFlags_err) {
        return false;
    }
    // The negative two's-complement range is one larger: with the sign bit set, allow
    // magnitude up to INT64_MAX+1 so INT64_MIN parses.
    bool neg = (flags & algo_NumParseFlags_neg) != 0;
    u64 max = u64(INT64_MAX) + u64(neg);
    if ((v > max) | (flags & algo_NumParseFlags_overflow)) {
        v = max;
    }
    if (neg) {
        v = -v;
    }
    result = i64(v);
    return true;
}

bool algo::TryParseU32(algo::StringIter &iter, u32 &result) {
    u32 v;
    u32 max = u32(-1);
    algo::NumParseFlags flags = TParseNumber<u32>(iter, v);
    if (flags & algo_NumParseFlags_err) {
        return false;
    }
    if ((v > max) | (flags & algo_NumParseFlags_overflow)) {
        v = max;
    }
    if (flags & algo_NumParseFlags_neg) {
        v = 0;
    }
    result = (u32)v;
    return true;
}

bool algo::TryParseU64(algo::StringIter &iter, u64 &result) {
    u64 v;
    algo::NumParseFlags flags = TParseNumber<u64>(iter, v);
    if (flags & algo_NumParseFlags_err) {
        return false;
    }
    if (flags & algo_NumParseFlags_overflow) {
        v = u64(-1);
    }
    if (flags & algo_NumParseFlags_neg) {
        v = 0;
    }
    result = v;
    return true;
}

bool algo::TryParseU128(algo::StringIter &iter, u128 &result) {
    u128 v;
    algo::NumParseFlags flags = TParseNumber<u128>(iter, v);
    if (flags & algo_NumParseFlags_err) {
        return false;
    }
    if (flags & algo_NumParseFlags_overflow) {
        v = u128(-1);
    }
    if (flags & algo_NumParseFlags_neg) {
        v = 0;
    }
    result = v;
    return true;
}

// -----------------------------------------------------------------------------

// Read a series of digits into RESULT and return success.
bool algo::TryParseDigits(algo::StringIter &S, double &result) {
    int inum;
    int limit = elems_N(S.expr);
    int c;
    if (S.index==limit) return false;
    c = S.expr[S.index];
    if (c>='0' && c<='9') {
        inum = c-'0';
        S.index++;
    } else {
        return false;
    }
    while (S.index<limit) {
        c = S.expr[S.index];
        if (c>='0' && c<='9') {
            if (inum >= ((INT_MAX-9)/10)) {
                goto long_case; // ignore:goto
            }
            inum=inum*10+c-'0';
            S.index++;
        } else {
            break;
        }
    }
    result = inum;
    return true;
 long_case:
    double num = inum;
    do{
        num=num*10+c-'0';
        S.index++;
        if (S.index==limit) {
            break;
        }
        c=S.expr[S.index];
    } while (c>='0' && c<='9');
    result = num;
    return true;
}

// TODO: document these more carefully
// Read digits N and return N / pow(10, length(N)); advance the index on success only.
bool algo::TryParseFraction(algo::StringIter &S, double &result) {
    int ifrac,idenom;
    strptr expr = S.expr;
    int limit = elems_N(expr);
    int c;
    if (S.index==limit) return false;
    c = expr[S.index];
    if (c>='0' && c<='9') {
        ifrac = c-'0';
        idenom = 10;
        S.index++;
    } else {
        return false;
    }
    while (S.index<limit) {
        c = expr[S.index];
        if (c>='0' && c<='9') {
            if (idenom >= (INT_MAX-9)/10) {
                goto long_case; // ignore:goto
            }
            ifrac = ifrac*10+c-'0';
            idenom *= 10;
            S.index++;
        } else {
            break;
        }
    }
    result = double(ifrac)/idenom;
    return true;
 long_case:
    double frac=ifrac,denom=idenom;
    do{
        frac = frac*10+c-'0';
        denom *= 10;
        S.index++;
        if (S.index==limit) {
            break;
        }
        c=expr[S.index];
    } while (c>='0' && c<='9');
    result = frac/denom;
    return true;
}

bool algo::TryParseDouble(algo::StringIter &iter, double &result) {
    int limit = elems_N(iter.expr);
    // skip whitespace
    while(iter.index < limit) {
        int c = iter.expr[iter.index];
        if (c==' '||c=='\n'||c=='\r'||c=='\t') {
            iter.index++;
            continue;
        } else {
            break;
        }
    }
    char c;
    int old_index = iter.index;
    if (iter.index == limit) {
        return false;
    }
    // skip prefix - or +
    c = iter.expr[iter.index];
    bool isneg = false;
    if (c == '-') {
        isneg=true;
        iter.index++;
        if (iter.index == limit) {
            iter.index = old_index;
            return false;
        }
        c = iter.expr[iter.index];
    } else if (c == '+') {
        iter.index++;
        if (iter.index == limit) {
            iter.index = old_index;
            return false;
        }
        c = iter.expr[iter.index];
    }
    double num;
    if (TryParseDigits(iter, num)) { // 0123.456
        if (SkipChar(iter, '.')) {
            double frac;
            if (TryParseFraction(iter,frac)) {
                num+=frac;
            }
        }
    } else if (c=='.') {    // .456
        iter.index++;
        if (!TryParseFraction(iter,num)) {
            iter.index = old_index;
            return false;
        }
    } else if ((c=='n' || c=='N') && elems_N(iter.expr) >= 2) { // nan
        bool ok = false;
        iter.index++;
        c = iter.expr[iter.index];
        if (c == 'a' || c =='A') {
            iter.index++;
            c = iter.expr[iter.index];
            if (c == 'n' || c == 'N') {
                ok = true;
                result = isneg ? -NAN : NAN;
            }
        }
        if (!ok) {
            iter.index = old_index;
        }
        return ok;
    } else if ((c=='i' || c=='I') && iter.index + 2 < limit) { // inf
        bool ok = false;
        iter.index++;
        c = iter.expr[iter.index];
        if (c == 'n' || c == 'N') {
            iter.index++;
            c = iter.expr[iter.index];
            if (c == 'f' || c == 'F') {
                ok = true;
                result = isneg ? -INFINITY : INFINITY;
                iter.index++;
            }
        }
        if (!ok) {
            iter.index = old_index;
        }
        return ok;
    } else {
        iter.index=old_index;    // error
        return false;
    }
    if (iter.index < limit) {    // e+123 or e-123
        c = iter.expr[iter.index];
        if (c == 'e' || c == 'E') {
            iter.index++;
            bool neg=false;
            if (iter.index < limit) {
                c = iter.expr[iter.index];
                if (c == '+') {
                    iter.index++;
                } else if (c == '-') {
                    iter.index++;
                    neg=true;
                }
            }
            if (!algo_lib::DigitCharQ(iter.Peek())) {
                iter.index = old_index;
                return false;
            }
            double exp;
            if (TryParseDigits(iter, exp)) {
                num *= pow(10.,double_NegateIf(exp,neg));
            } else {
                iter.index = old_index;
                return false;
            }
        }
    }
    switch (iter.Peek()) {
    case 'B':
        num *= 1e9;
        goto found_scaling_factor; // ignore:goto
    case 'M':
        num *= 1e6;
    found_scaling_factor:
        iter.GetChar();
    }
    result = isneg ? -num : num;    // return result (maybe negate)
    return true;
}

// Set RESULT to the number TEXT holds whole: TryParseDouble reads it, leading white space
// allowed, to its end.  Return false, RESULT unchanged, for an empty text, no number, or a
// number followed by anything.  The whole-text forms of TryParse*, for a text that must be
// one number: a field, an attribute, a version part.
bool algo::ParseWholeDoubleMaybe(strptr text, double &result) {
    algo::StringIter iter(text);
    double value = 0;
    bool ok = algo::TryParseDouble(iter, value) && iter.EofQ();
    if (ok) {
        result = value;
    }
    return ok;
}

// True when the integer TEXT holds, past leading white space and a '+', fits the type T:
// TryParse* saturates or wraps a number past its type, and a whole-text parse refuses one.
template<class T> static bool IntFitsQ(strptr text) {
    i32 i = 0;
    while (i < elems_N(text) && algo_lib::WhiteCharQ(text[i])) {
        i++;
    }
    i += i < elems_N(text) && text[i] == '+' ? 1 : 0;
    T value = 0;
    std::from_chars_result res = std::from_chars(text.elems + i, text.elems + elems_N(text), value);
    return res.ec == std::errc() && res.ptr == text.elems + elems_N(text);
}

// Set RESULT to the u64 TEXT holds whole (TryParseU64 to its end, within the type); false,
// RESULT unchanged, for any other text, a number past 2^64-1 included (ParseWholeDoubleMaybe).
bool algo::ParseWholeU64Maybe(strptr text, u64 &result) {
    algo::StringIter iter(text);
    u64 value = 0;
    bool ok = algo::TryParseU64(iter, value) && iter.EofQ() && IntFitsQ<u64>(text);
    if (ok) {
        result = value;
    }
    return ok;
}

// Set RESULT to the i64 TEXT holds whole (TryParseI64 to its end, within the type); false,
// RESULT unchanged, for any other text, a number past the type included.
bool algo::ParseWholeI64Maybe(strptr text, i64 &result) {
    algo::StringIter iter(text);
    i64 value = 0;
    bool ok = algo::TryParseI64(iter, value) && iter.EofQ() && IntFitsQ<i64>(text);
    if (ok) {
        result = value;
    }
    return ok;
}

// Set RESULT to the i32 TEXT holds whole (TryParseI32 to its end, within the type); false,
// RESULT unchanged, for any other text, a number past the type included.
bool algo::ParseWholeI32Maybe(strptr text, i32 &result) {
    algo::StringIter iter(text);
    i32 value = 0;
    bool ok = algo::TryParseI32(iter, value) && iter.EofQ() && IntFitsQ<i32>(text);
    if (ok) {
        result = value;
    }
    return ok;
}

// Return the characters from the current position up to the next SEPARATOR, taken at
// EOF if absent, and skip the SEPARATOR.
strptr algo::GetTokenStrptr(StringIter &iter, const strptr& separator) {
    int i = FindFrom(iter.expr, separator, iter.index);
    strptr result;
    if (i==-1) {
        result=iter.Rest();
        iter.index=elems_N(iter.expr);
    } else {
        result=qGetRegion(iter.expr, iter.index,i-iter.index);
        iter.index=i+elems_N(separator);
    }
    return result;
}

// -----------------------------------------------------------------------------

// If the next characters match STR, skip them and return true; CASE_SENS picks case
// sensitive comparison.
bool algo::SkipStrptr(StringIter &iter, strptr str, bool case_sens) {
    bool match = StrEqual(GetRegion(iter.expr, iter.index, elems_N(str)), str, case_sens);
    iter.index += match ? elems_N(str) : 0;
    return match;
}

// -----------------------------------------------------------------------------

// Case-sensitive version
bool algo::SkipStrptr(StringIter &iter, strptr str) {
    return SkipStrptr(iter,str,true);
}

// -----------------------------------------------------------------------------

i64 algo::ParseI64(StringIter &iter, i64 dflt) {
    i64 result;
    return TryParseI64(iter, result) ? result : dflt;
}

// Convert a string to a number; return DFLT on error or an empty string.  Junk at the
// end is ignored; use the StringIter version to check for junk, or the -X version to
// throw.
u64 algo::ParseU64(StringIter &iter, u64 dflt) {
    u64 result;
    return TryParseU64(iter, result) ? result : dflt;
}

int algo::ParseI32(StringIter &iter, int dflt) {
    int result = dflt;
    if (TryParseI32(iter, result)) {
        return result;
    }
    return dflt;
}

u32 algo::ParseU32(StringIter &iter, u32 dflt) {
    u32 result = dflt;
    if (TryParseU32(iter, result)) {
        return result;
    }
    return dflt;
}

int algo::StringIter::GetDigit(int dflt) {
    if (index < elems_N(expr)) {
        int c = expr[index];
        index++;
        if (c>='0' && c<='9') {
            return c-'0';
        }
    }
    return dflt;
}

// -----------------------------------------------------------------------------

void algo_lib::RunCsvParse(algo_lib::CsvParse &csvparse) {
    ary_tok_RemoveAll(csvparse);
    int i=0;
    bool allowquote = csvparse.quotechar1 || csvparse.quotechar2;
    char *chars=csvparse.input.elems;
    int lim=csvparse.input.n_elems;
    // separator outside quotes: add the current val to the token array; inside quotes:
    // replace a double quote with whitespace after token start: skip
    while (i<lim) {
        cstring &curval=ary_tok_Alloc(csvparse);
        int quote=-1;
        // START READING TOKEN; with quotes enabled, skip leading whitespace
        if (allowquote) {
            for (; i<lim && (chars[i] != csvparse.sep && WhiteCharQ(chars[i])); i++) {
            }
        }
        // SCAN QUOTES
        if (i<lim && allowquote) {
            if (chars[i]==csvparse.quotechar1 || chars[i]==csvparse.quotechar2) {
                quote=chars[i];
                for (i++; i<lim; i++) {
                    if (chars[i]==quote) {
                        i++;
                        if (i < lim && chars[i]==quote) {// double quote = escape char
                            ch_Alloc(curval)=chars[i];
                        } else {
                            quote=0;// closing quote found
                            break;
                        }
                    } else {
                        ch_Alloc(curval)=chars[i];// default: add char to current value
                    }
                }
                // skip trailing whitespace after quote
                for (; i<lim && (chars[i] != csvparse.sep && WhiteCharQ(chars[i])); i++) {
                }
            }
        }
        // READ REST OF TOKEN UNTIL SEPARATOR
        // NOTE: a token like "B"C is read as "BC"
        for (; i<lim; i++) {
            if (chars[i]==csvparse.sep) {
                i++;
                if (i==lim) {
                    cstring &tok = ary_tok_Alloc(csvparse);// trailing separator -> create empty token
                    (void)tok;
                }
                break;// end of token
            } else {
                ch_Alloc(curval)=chars[i];// default: add char to current value
            }
        }
        // if still inside quote, note this
        csvparse.openquote = quote !=0;
        // END READ TOKEN
    }
}

// Find the first MATCH in S and return its range, or an empty range at the end of S.
algo::i32_Range algo::substr_FindFirst(const aryptr<char> &s, const aryptr<char> &match) {
    int len = elems_N(match);
    int lim = elems_N(s) - (len-1);
    for (int i=0; i< lim; i++) {
        // the first-byte test skips the region compare at most positions
        if ((len == 0 || s.elems[i] == match.elems[0]) && qGetRegion(s,i,len) == match) {
            return i32_Range(i,i+len);
        }
    }
    return i32_Range(elems_N(s),elems_N(s));
}

// Search right to left; on failure return an empty range at the start of S.
algo::i32_Range algo::substr_FindLast(const aryptr<char> &s, const aryptr<char> &match) {
    int len = elems_N(match);
    rrep_(i,elems_N(s) - (len-1)) {
        // the first-byte test skips the region compare at most positions
        if ((len == 0 || s.elems[i] == match.elems[0]) && qGetRegion(s,i,len) == match) {
            return i32_Range(i,i+len);
        }
    }
    return i32_Range(0,0);
}

// Strip leading whitespace, return new strptr.
strptr algo::TrimmedLeft(strptr s) {
    i64 i=0;
    for (; i<elems_N(s) && algo_lib::WhiteCharQ(s[i]); i++) {
    }
    return RestFrom(s,i);
}

// Strip trailing whitespace, return new strptr.
strptr algo::TrimmedRight(strptr s) {
    i64 i=elems_N(s);
    for (; i>0 && algo_lib::WhiteCharQ(s[i-1]); i--) {
    }
    return FirstN(s,i);
}

// TrimmedLeft + TrimmedRight
strptr algo::Trimmed(strptr s) {
    return TrimmedLeft(TrimmedRight(s));
}

// Scan STR for SEP, assumed beyond the right end if absent.  LEFT receives the
// characters left of it and STR the characters right of it:
// "abc.def", '.' -> left "abc", str "def"; "abc-def" -> left "abc-def", str "".
void algo::NextSep(algo::strptr &str, char sep, algo::strptr &left) {
    i64 i=0;
    i64 j=str.n_elems;// start of str's next value
    left.elems=str.elems;
    for (; i<str.n_elems; i++) {
        if (str.elems[i] == sep) {
            j=i+1;
            break;
        }
    }
    left.n_elems=i;
    str.elems += j;
    str.n_elems -= j;
}

// -----------------------------------------------------------------------------

void algo::Word_curs_Reset(Word_curs &curs, strptr text) {
    curs.text  = text;
    curs.index = 0;
    Word_curs_Next(curs);
}

void algo::Word_curs_Next(Word_curs &curs) {
    char *elems = curs.text.elems;
    i64 index = curs.index;
    while (index < curs.text.n_elems && algo_lib::WhiteCharQ(elems[index])) {// skip white chars before word
        index++;
    }
    curs.token.elems = elems + index;
    while (index<curs.text.n_elems && !algo_lib::WhiteCharQ(elems[index])) {// skip to first white char
        index++;
    }
    curs.token.n_elems = elems + index - curs.token.elems;
    curs.index=index;
}

// -----------------------------------------------------------------------------

// Skip leading whitespace, read the next word (GetWordCharf) and compare it to
// TYPETAG, then skip whitespace after it.  Return true on a match; otherwise IN_STR
// is unchanged.  " a  b " with tag "a" leaves "b ".
bool algo::StripTypeTag(strptr &in_str, strptr typetag) {
    algo::StringIter iter(in_str);
    iter.Ws();             // skip leading whitespace
    strptr w = GetWordCharf(iter); // read next word
    bool retval = w == typetag;    // compare
    if (retval) {
        iter.Ws();      // skip subsequent whitespace
        in_str = iter.Rest();   // save rest of string
    }
    return retval;
}

// -----------------------------------------------------------------------------

// Limit S to LEN characters, appending "..." when trimmed.
tempstr algo::LimitLengthEllipsis(strptr s, i64 len) {
    tempstr ret;
    ret << FirstN(s,len);
    if (elems_N(s) > len) {
        // Replace last few characters with '.'
        for (u32 i=0; i<3; i++) {
            if (ret.ch_n > i) {
                ret.ch_elems[ret.ch_n-1-i]='.';
            }
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

algo::i32_Range algo::ch_FindFirst(const algo::strptr &s, char match) {
    int lim = ch_N(s);
    for (int i=0; i < lim; i++) {
        if (s.elems[i] == match) {
            return i32_Range(i,i+1);
        }
    }
    return i32_Range(lim,lim);
}

// -----------------------------------------------------------------------------

algo::i32_Range algo::ch_FindLast(const algo::strptr &s, char match) {
    rrep_(i,ch_N(s)){
        if (s.elems[i] == match) {
            return i32_Range(i,i+1);
        }
    }
    return i32_Range(0,0);
}


bool algo::strptr_ReadStrptrMaybe(strptr , strptr ){
    return false;
}

// -----------------------------------------------------------------------------

// Append / to STR unless it already ends in one: str << dirname << MaybeDirSep <<
// filename.  The separator is always /; use ToWindowsPath for windows pathnames.
void algo::MaybeDirSep(cstring &str) {
    if (ch_N(str)) {
        char last=ch_qLast(str);
        if (last!='\\' && last!='/') {
            str<<"/";
        }
    }
}

// -----------------------------------------------------------------------------

algo::Attr_curs::Attr_curs() {
    valid=false;
}

// -----------------------------------------------------------------------------

void algo::Attr_curs_Reset(Attr_curs &curs, strptr line) {
    curs.iter=algo::StringIter(line);
    curs.valid=true;
    Attr_curs_Next(curs);
}

// -----------------------------------------------------------------------------

void algo::Attr_curs_Next(Attr_curs &curs) {
    ch_RemoveAll(curs.name);
    ch_RemoveAll(curs.value);
    // skip whitespace
    int start = curs.iter.index;
    curs.iter.Ws();
    curs.valid = !curs.iter.EofQ() && curs.iter.Peek() != '#';
    // scan name/value
    if (curs.valid) {
        cstring_ReadCmdarg(curs.value, curs.iter, false);
        if (SkipChar(curs.iter, ':')) {
            TSwap(curs.name,curs.value);
            bool ok = cstring_ReadCmdarg(curs.value, curs.iter, true);
            curs.valid &= ok;
        }
        curs.valid &= curs.iter.index > start;
    }
}

// -----------------------------------------------------------------------------

// Compare two strings whose start address is 16-byte aligned.  Do not use this function.
bool algo::AlignedEqual(strptr a, strptr b) {
#ifdef AOS_SSE42
    i32 remains=a.n_elems;
    if (remains != (i32)b.n_elems) {
        return false;
    }
    __m128i A;
    __m128i B;
    while (remains>0) {
        A=*(__m128i*)(a.elems);
        B=*(__m128i*)(b.elems);
        int c = _mm_cmpestri(B, remains
                             , A, remains
                             , _SIDD_CMP_EQUAL_ORDERED);
        if (c!=0) {
            return 0;
        }
        a.elems += 16;
        b.elems += 16;
        remains -= 16;
    }
    return 1;
#else
    return StrEqual(a, b, true);
#endif
}

// -----------------------------------------------------------------------------

// Append TEXT to OUT line by line, re-indented, the first line at INDENT levels of four
// spaces.  A line whose code ends with '{' (or '{' then only '}') indents the lines
// after it; a line whose code starts with '}' and holds no other '}' outdents itself
// and the lines after.  A // comment ends the line's brace scan and is copied as is;
// /* */ comments are not understood.  Trailing whitespace is dropped and a line
// beginning with # prints at column zero.
void algo::InsertIndent(algo::cstring &out, strptr text, int indent) {
    const char *p = text.elems;
    const char *end = text.elems + text.n_elems;
    while (p < end) {
        const char *nl = (const char*)memchr(p, '\n', end - p);
        const char *tend = nl ? nl : end;
        while (tend > p && algo_lib::WhiteCharQ(tend[-1])) {
            tend--;
        }
        // the code of a line runs from its first non-blank character to the first // comment
        const char *lstart = p;
        while (lstart < tend && algo_lib::WhiteCharQ(*lstart)) {
            lstart++;
        }
        const char *cend = tend;
        const char *q = (const char*)memchr(lstart, '/', tend - lstart);
        while (q && cend == tend) {
            if (q + 1 < tend && q[1] == '/') {
                cend = q;
            } else {
                q = (const char*)memchr(q + 1, '/', tend - q - 1);
            }
        }
        const char *last = cend;
        while (last > lstart && (algo_lib::WhiteCharQ(last[-1]) || last[-1] == '}')) {
            last--;
        }
        bool lcurly = last > lstart && last[-1] == '{';
        bool rcurly = lstart < cend && *lstart == '}' && memchr(lstart + 1, '}', cend - lstart - 1) == NULL;
        int next_indent = indent;
        if (rcurly) {
            indent--;
            next_indent--;
        }
        if (lcurly) {
            next_indent++;
        }
        int nspace = lstart < tend && *p != '#' ? i32_Max(indent, 0) * 4 : 0;
        int nchar = int(tend - lstart);
        algo::aryptr<char> dst = ch_AllocN(out, nspace + nchar + 1);
        memset(dst.elems, ' ', nspace);
        memcpy(dst.elems + nspace, lstart, nchar);
        dst.elems[nspace + nchar] = '\n';
        indent = i32_Max(next_indent, 0);
        p = nl ? nl + 1 : end;
    }
}

// -----------------------------------------------------------------------------

// Convert a unix path to a windows path by replacing slashes with backslashes.
tempstr algo::ToWindowsPath(strptr path) {
    tempstr ret;
    for (int i=0; i<path.n_elems; i++) {
        if (path[i] == ':') {
            // not an allowed character
        } else if (path[i] == '/') {
            if (ret.ch_n && ret.ch_elems[ret.ch_n-1]=='\\') {
                // remove double slashes
            } else {
                ch_Alloc(ret) = '\\';
            }
        } else {
            ch_Alloc(ret) = path[i];
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// compatibility
void algo::reset(algo::cstring &lhs) {
    ch_RemoveAll(lhs);
}

// -----------------------------------------------------------------------------

void algo::DayRange_curs_Reset(algo::DayRange_curs &curs, const algo::DayRange& range) {
    curs.cur = range.start;
    curs.end = range.end;
}

void algo::DayRange_curs_Next(algo::DayRange_curs &curs) {
    auto t_cur = algo::GetLocalTimeStruct(curs.cur);
    t_cur.tm_mday++;
    t_cur.tm_isdst  = -1;
    curs.cur = ToUnTime(t_cur);
}

bool algo::DayRange_curs_ValidQ(algo::DayRange_curs &curs) {
    return curs.cur <= curs.end;
}

algo::UnTime& algo::DayRange_curs_Access(algo::DayRange_curs &curs) {
    return curs.cur;
}

// -----------------------------------------------------------------------------

algo::u64_Ranges_curs::u64_Ranges_curs() : cur(0), end(0), valid(false) {
}

void algo::u64_Ranges_curs_Reset(algo::u64_Ranges_curs &curs, strptr str) {
    curs.iter.expr = str;
    curs.iter.index = 0;
    curs.cur = 0;
    curs.end = 0;
    u64_Ranges_curs_Next(curs);
}

void algo::u64_Ranges_curs_Next(algo::u64_Ranges_curs &curs) {
    if (curs.cur++ >= curs.end) {
        curs.valid = !curs.iter.EofQ()
            && algo_lib::DigitCharQ(curs.iter.Ws().Peek()) // disallow negatives
            && TryParseU64(curs.iter,curs.cur);
        curs.end = curs.cur;
        if (curs.valid) {
            char c = curs.iter.Ws().Peek();
            if (c== '-') {
                curs.iter.GetChar();
                curs.valid = TryParseU64(curs.iter,curs.end);
                c = curs.iter.Ws().Peek();
            }
            if (c==',') {
                curs.iter.GetChar();
            }

        }
    }
    curs.valid &= curs.cur <= curs.end;
}

bool algo::u64_Ranges_curs_ValidQ(algo::u64_Ranges_curs &curs) {
    return curs.valid;
}

u64 &algo::u64_Ranges_curs_Access(algo::u64_Ranges_curs &curs) {
    return curs.cur;
}

// -----------------------------------------------------------------------------

void algo::Append(algo::u64_RangesList &p, u64 item) {
    if (!p.pending) {
        p.start = item;
        p.end = item;
        p.pending = true;
    } else if (item == p.end+1) {
        ++p.end;
    } else {
        Yield(p);
    }
}

strptr algo::Yield(algo::u64_RangesList &p) {
    if (p.pending) {
        p.pending = false;
        if (p.start == p.end) {
            p.result << p.ls << p.start ;
        } else {
            p.result << p.ls << p.start << "-" << p.end;
        }
    }
    return p.result;
}


// -----------------------------------------------------------------------------

void algo::Sep_curs_Reset(algo::Sep_curs &curs, strptr line, char sep) {
    curs.rest  = line;
    curs.sep   = sep;
    curs.state = Sep_curs::State::normal;
    curs.index = -1;
    Sep_curs_Next(curs);
}

void algo::Sep_curs_Next(algo::Sep_curs &curs) {
    switch (curs.state) {
    case Sep_curs::State::normal:
        {
            int pos = FindChar(curs.rest,curs.sep);
            if (pos>=0) {
                curs.token = ch_FirstN(curs.rest,pos);
                curs.rest = RestFrom(curs.rest,pos+1);
            } else {
                curs.token = curs.rest;
                curs.rest = strptr();
                curs.state = Sep_curs::State::last;
            }
            ++curs.index;
            break;
        }
    case Sep_curs::State::last:
        curs.state = Sep_curs::State::invalid;
        break;
    default:
        break;
    }
}

// Set OUT to TEXT unless OUT holds text already, so the first of several reasons
// stays: a parser records the error that explains the rest.
void algo::SetIfEmpty(algo::cstring &out, algo::strptr text) {
    if (ch_N(out) == 0) {
        out = text;
    }
}
