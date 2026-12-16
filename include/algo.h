// Copyright (C) 2024-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2012 AlgoEngineering LLC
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
// Header: include/algo.h -- Main header
//

#pragma once

#include "include/sysincl.h"
#include "include/typedef.h"
#include "include/u128.h"
#include "include/define.h"
#include "include/gen/_gen.h"
#include "include/gen/algo_gen.h"
#include "include/gen/algo_lib_gen.h"

// STRUCTS
namespace algo {
    struct RegxMacro {
        char c;
        const char *crange;
    };

    // -----------------------------------------------------------------------------

    template<class T>
    struct Renew {
        T &t;
        Renew(T &in_t) : t(in_t){
        }
        ~Renew() {
            new (&t)T;
        }
    };

    // -----------------------------------------------------------------------------
    // Cursor support for directory scanning:
    // ind_beg(Dir_curs,entry,"*.gcov") {
    // }ind_end;
    //
    // ind_beg(Dir_curs,entry,".atf_ci/covbuild/*.xml.errors") {
    // }ind_end;
    struct Dir_curs {
        typedef DirEntry ChildType;
        DirEntry E;
    };

    // -----------------------------------------------------------------------------
    // Cursor for reading a text file line by line
    // ind_beg(FileLine_curs,line,filename") {
    // }ind_end;
    // Access current line number with ind_curs(line).i+1
    struct FileLine_curs {
        typedef strptr ChildType;
        algo_lib::InTextFile file;// current file
        strptr line;// current line
        i64 i;// current line number - 1 (for compatibility with array iteration)
        Bool eof;
    };

    struct StringIter {
        strptr expr;
        int    index;

        explicit StringIter(strptr s=strptr(), int in_index=0) : expr(s), index(in_index) {
        }
        char        Peek();
        char        GetChar();
        strptr      Rest();
        StringIter  &Ws();
        bool        EofQ() const;
        int         GetDigit(int dflt=-1);
    };

    // -----------------------------------------------------------------------------
    // List formatting helper.
    // When printed for the first time, prints nothing
    // When printed subsequently, prints specified string.
    // Usage:
    // ListSep ls(",");
    // for (i=0; i<3; i++) {
    //     str << ls << i;
    // }
    // Result: 1,0,2

    struct ListSep {
        strptr sep;
        mutable int iter;
        inline ListSep(strptr sep_=", ");
    };

    // -----------------------------------------------------------------------------
    // Line cursor (works with ind_beg/ind_end)
    // Usage:
    // ind_beg(Line_curs,line,file_contents) {
    //     prlog(line);
    // }ind_end;
    struct Line_curs {
        typedef strptr ChildType;
        StringIter contents;
        bool eof;
        i64 i;
        strptr line;
        inline Line_curs();
    };

    // Deadline-bounded retry loop.  Used as
    //     ind_beg(algo::retry_curs, retry, 10 * scale) {
    //         got = ...;
    //         retry.accept   = want == got;
    //         retry.comment << "wanted " << want << ", got " << got;
    //     }ind_end;
    // The body runs until it sets retry.accept (loop ends, success) or the
    // WAIT-second budget passed to Reset is spent, at which point the last
    // retry.comment is raised as the failure -- or, with Reset's failok flag
    // (ind_beg(algo::retry_curs, retry, 10, true)), logged once and the loop
    // simply ends, for conditions worth waiting for but legal to proceed
    // without.  Callers scale WAIT themselves
    // (e.g. multiply by a slow-build factor).  comment is cleared before each
    // iteration -- the body just appends.  The cursor sleeps one poll interval
    // between attempts.
    // When algo_lib::_db.cmdline.verbose is set, the loop logs a line each time
    // the comment differs from the one before, a dot for each second that
    // passes with no change, and a verdict line when it ends.  The body runs with
    // the verbose log category off, so a command it runs does not echo once per
    // attempt; the comment is what the log carries for the body.
    struct retry_curs {
        typedef retry_curs ChildType;
        bool          accept;        // body sets true once the condition holds
        bool          failok;        // budget exhaustion ends the loop instead of raising
        algo::cstring comment;       // body's explanation (just append to it)
        algo::cstring prev_comment;  // comment of the last logged line
        double        deadline_sec;  // total budget passed to Reset
        algo::UnTime  t0;            // loop start
        i32           niter;         // completed attempts
        i32           nsec;          // whole seconds of the loop the log accounts for
        bool          mute;          // this cursor turned verbose off for the body
        inline retry_curs();
        inline ~retry_curs();
    };

    // Word cursor (works with ind_beg/ind_end)
    // Usage:
    // ind_beg(Word_curs,word,line) {
    //     prlog(word);
    // }ind_end;
    // Whitespace separator characters before and in between words are discarded.
    // So, " aaa     b" is two tokens, "aaa" and "b";
    //
    struct Word_curs {
        typedef strptr ChildType;
        strptr text;
        strptr token;// current token
        i64 index;// current index (may be past token.end)
        inline Word_curs();
    };

    // A cursor keeps a view into the text it walks.  ind_beg calls Reset in a
    // statement of its own, so a temporary that owns the text, such as a
    // function's tempstr result, is freed before the first step.  This overload
    // refuses that call at compile time; bind the result to a local first.
    // A tempstr is a cstring, so it binds here too.
    void Word_curs_Reset(Word_curs &curs, algo::cstring &&text) = delete;

    // Token cursor (works with ind_beg/ind_end)
    // Tokens are separated by sep char.
    // Usage:
    // ind_beg(Sep_curs,token,line,sep) {
    //     prlog("Token number "<<ind_curs(token).index<<" is "<<token);
    // }ind_end;
    // Consecutive separators are not collapsed i.e. empty token is issued between them.
    // If no separator found, the token is entire string even it is an empty string.
    struct Sep_curs {
        typedef strptr ChildType;
        strptr rest;
        char   sep;
        strptr token; // current token
        int    index; // token index starts from 0, not needed for cursor, just for convenience
        enum State {  // state machine:
            normal,   // valid token before separator
            last,     // valid token before eol
            invalid   // invalid token
        } state;
        inline Sep_curs();
    };

    // Refuse an owning temporary, as Word_curs_Reset does.
    void Sep_curs_Reset(algo::Sep_curs &curs, algo::cstring &&line, char sep) = delete;

    // -----------------------------------------------------------------------------
    // Unsigned integer ranges cursor
    // Usage:
    // ind_beg(u64_Ranges_curs,i,"1,5,8-10,14-16") {
    //     // u64 &i iterates over 1, 5, 8, 9, 10, 14, 15, 16
    // }ind_end;
    // Note:
    // - iteration is done exactly as it is written - no sorting or de-duplication happens;
    // - values or ranges are comma-separated;
    // - ranges are inclusive, syntax: begin value, minus sign, end value;
    // - range where end value is less than begin one is ignored (no swap);
    // - except whitespace, extra characters are not allowed (double comma is error);
    // - iteration stops on first syntax error.
    struct u64_Ranges_curs {
        typedef u64 ChildType;
        algo::StringIter iter;
        u64              cur;
        u64              end;
        bool             valid;
        u64_Ranges_curs();
    };

    // Refuse an owning temporary, as Word_curs_Reset does.
    void u64_Ranges_curs_Reset(algo::u64_Ranges_curs &curs, algo::cstring &&str) = delete;

    // Unsigned integer ranges packer
    // Usage:
    // u64_RangesList p;
    // Append(p,1);
    // Append(p,2);
    // Append(p,3);
    // Append(p,5);
    // Yield(p); //evaluates to "1-3,5", which is iterable with u64_Ranges_curs
    // Note:
    // - only succesive numbers are packed, not global, e.g. 1,3,2 is not packed
    struct u64_RangesList {
        cstring       result;
        algo::ListSep ls;
        bool          pending;
        u64           start;
        u64           end;
    };

    // -----------------------------------------------------------------------------
    // Day range cursor from start to end
    struct DayRange_curs {
        typedef algo::UnTime ChildType;
        algo::UnTime         cur;
        algo::UnTime         end;
        DayRange_curs() : cur(), end() {};
    };

    // -----------------------------------------------------------------------------
    // tempstr: temporary string.
    // the system maintains a stack of several global temporary strings which are used
    // to build up string expressions with few allocations.
    // when tempstr is assigned to tempstr, the assignment is a move (right hand side is emptied).
    struct tempstr : cstring {
        tempstr();
        explicit tempstr(const cstring &rhs) : cstring(rhs){}
        explicit tempstr(const strptr& rhs) : cstring(rhs){}
        tempstr(const tempstr &rhs);// move ctor.
        void operator=(strptr s) { cstring::operator =(s); }
        void operator=(const tempstr &s) { operator=(strptr(s)); }
        ~tempstr();
        operator strptr() const { return strptr((char*)ch_elems,ch_n); }
    };

    // -----------------------------------------------------------------------------
    // string descriptor, used for testing of amc-generated strings

    struct StringDesc {
        InitFcn         Init;
        SetnumFcn       SetnumMaybe;
        Geti64Fcn       Geti64;
        GetaryFcn       Getary;
        algo::Smallstr100   smallstr;
        algo::Smallstr50    strtype;
        char            pad;
        u32         base;
        u32         max_length;
        u32         min_length;
        u64         numtype_max;
        i64         numtype_min;
        bool            issigned;
    };

    // -----------------------------------------------------------------------------
    // Ssim tuple attribute cursor
    // Usage:
    // ind_beg(Attr_curs,attr,"a:b c:d") {
    //     attr.name == "a";
    //     attr.value == "b";
    // }ind_end;
    struct Attr_curs { // algo.Attr_curs
        typedef Attr_curs ChildType;
        algo::StringIter iter;
        tempstr          name;
        tempstr          value;
        bool             valid;
        Attr_curs();
    };

    // Refuse an owning temporary, as Word_curs_Reset does.
    void Attr_curs_Reset(Attr_curs &curs, algo::cstring &&line) = delete;

    struct TimeStruct : tm {
        int  tm_nsec;
        bool tm_neg;
        inline TimeStruct();
        inline TimeStruct(const struct tm &t);
    };

    static const i64 MSECS_PER_DAY     = 60*60*24*1000;
    static const i64 SECS_PER_DAY      = 60*60*24;
    static const i64 SECS_PER_HOUR     = 60*60;
    static const i64 SECS_PER_MIN      = 60;
    static const i64 UNTIME_PER_SEC    = 1*1000*1000*1000;
    static const i64 UNTIME_PER_MSEC   = 1*1000*1000;
    static const i64 UNTIME_PER_USEC   = 1*1000;
    static const i64 WTIME_OFFSET   = 116444736000000000LL;
    static const i64 WTIME_PER_SEC  = 10000000;
    static const i64 WTIME_PER_MSEC = 10000;
    static const i64 WTIME_PER_USEC = 10;
    // The most digits a scaled integer holds (ReadScaledMaybe, PrintScaled): an i128 holds
    // 38, the widest decimal Parquet, Iceberg and Spark take.
    static const i32 MAX_SCALED_DIGIT = 38;

    struct Alloc {
        void *ctx;
        BeginAllocFcn begin;        // Begin allocating block of LEN bytes. Return NULL if unable to
        EndAllocFcn end;        // End allopcating block of LEN bytes. Must match values yielded by AllocBegin
        template<class T> Alloc(T &in_ctx, void *(*in_BeginAlloc)(T&, i32), void (*in_EndAlloc)(T&, void *, i32)) {
            ctx=&in_ctx;
            begin=BeginAllocFcn(in_BeginAlloc);
            end=EndAllocFcn(in_EndAlloc);
        }
        Alloc() {
        }
    };
}

// -----------------------------------------------------------------------------
// definition for an inline template to make clangd happy.
namespace algo {
    template<class T> inline tempstr &operator <<(const tempstr &lhs, const T &rhs);
}

// functions in algo_lib from algo namespace
namespace algo { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib/algo/arg.cpp -- Parse command-line
    //
    strptr gitinfo_Get();

    // -------------------------------------------------------------------
    // cpp/lib/algo/backtrace.cpp -- Print stack trace in case of crash
    //

    // Append the call stack to OUT, one algo_lib.retaddr line per frame, from the frame at START_IP
    // outward; when no frame matches START_IP, from the caller of ShowStackTrace.
    // START_EXACT says START_IP is the faulting instruction of a signal; otherwise it is a return
    // address, and each return address names the function holding the call before it.
    void ShowStackTrace(uintptr_t start_ip, bool start_exact, cstring &out);
    void FatalErrorExit(const char *a) __attribute__((noreturn));

    // catch fatal signals and show backtrace
    void SetupFatalSignals();

    // -------------------------------------------------------------------
    // cpp/lib/algo/base64.cpp -- base64 encoding
    //

    // print base64-encoded string
    void strptr_PrintBase64(strptr str, cstring &out);

    // Append the bytes STR encodes to OUT.  False when STR holds a character outside the alphabet,
    // which is skipped like padding.
    bool strptr_ReadBase64(strptr str, cstring &out);

    // Append STR to OUT in base64url (RFC 4648 section 5): the base64 alphabet with -
    // and _ in place of + and /, and no padding, so the value stands unescaped in a
    // url, a query string or a part of a JWT.
    void strptr_PrintBase64Url(strptr str, cstring &out);

    // Append the bytes STR, base64url text, encodes to OUT: - and _ read as + and /,
    // and padding may be present or absent.  The text ends at the first '=', so the
    // bytes after padding decode to nothing, as an HTTP2-Settings header reads.  False
    // when the text holds a character outside the alphabet, as strptr_ReadBase64 says.
    bool strptr_ReadBase64Url(strptr str, cstring &out);

    // -------------------------------------------------------------------
    // cpp/lib/algo/bin_decode.cpp
    //

    // single byte
    bool DecodeU8(algo::memptr &buf, u8 &result);

    // single byte, signed
    bool DecodeI8(algo::memptr &buf, i8 &result);

    // single byte, boolean
    bool DecodeBoolean(algo::memptr &buf, bool &result);

    // two-byte, big-endian
    bool DecodeBEU16(algo::memptr &buf, u16 &result);

    // two-byte, big endian, signed
    bool DecodeBEI16(algo::memptr &buf, i16 &result);

    // four-byte, big-endian
    bool DecodeBEU32(algo::memptr &buf, u32 &result);

    // four-byte, big-endian signed
    bool DecodeBEI32(algo::memptr &buf, i32 &result);

    // eight-byte, big-endian
    bool DecodeBEU64(algo::memptr &buf, u64 &result);

    // eight-byte, big-endian signed
    bool DecodeBEI64(algo::memptr &buf, i64 &result);

    // four-byte, little-endian
    bool DecodeLEU32(algo::memptr &buf, u32 &result);

    // four-byte, little-endian signed
    bool DecodeLEI32(algo::memptr &buf, i32 &result);

    // eight-byte, little-endian
    bool DecodeLEU64(algo::memptr &buf, u64 &result);

    // eight-byte, little-endian signed
    bool DecodeLEI64(algo::memptr &buf, i64 &result);
    bool DecodeBEF64(algo::memptr &buf, double &result);

    // Decode an IEEE 754 half (float16), little-endian: sign, 5 bits of exponent, 10 of
    // fraction.  RESULT is its value, which every double holds exactly.
    bool DecodeLEF16(algo::memptr &buf, double &result);
    bool DecodeLEF32(algo::memptr &buf, float &result);
    bool DecodeLEF64(algo::memptr &buf, double &result);

    // continuation bit (bit 7 of each byte), little-endian, u32.
    // A value above 0xffffffff, a varint over five bytes or an unterminated one leaves BUF and RESULT alone.
    // Pinned by atf_unit algo_lib.DecodeVLCLERange.
    bool DecodeVLCLEU32(algo::memptr &buf, u32 &result);

    // continuation bit (bit 7 of each byte), little-endian, u32, signed zigzag
    // sign - bit 0 (lsb)
    // unsigned mantissa - bits 1..N (msb)
    bool DecodeVLCLEI32Z(algo::memptr &buf, i32 &result);

    // continuation bit (bit 7 of each byte), little-endian, u64.
    // A value above 64 bits, a varint over ten bytes or an unterminated one leaves BUF and RESULT alone.
    // Pinned by atf_unit algo_lib.DecodeVLCLERange.
    bool DecodeVLCLEU64(algo::memptr &buf, u64 &result);

    // continuation - bit 7 (msb) of each byte, little-endian, signed zigzag:
    // sign - bit 0 (lsb)
    // unsigned mantissa - bits 1..N (msb)
    bool DecodeVLCLEI64Z(algo::memptr &buf, i64 &result);

    // N bytes, raw.  N comes from the wire, so it is accepted only in [0,bytes remaining in BUF];
    // anything else leaves BUF and RESULT alone.  N is signed 64-bit so no caller's length wraps in.
    // Pinned by atf_unit algo_lib.DecodeNRange.
    bool DecodeNBytes(algo::memptr &buf, i64 n, algo::memptr &result);

    // N bytes, a big-endian two's complement integer of any width, as an Avro or Parquet
    // decimal holds its unscaled value.  The bytes above the low sixteen may only extend the
    // sign: a value wider than 128 bits, or an N outside [1,bytes remaining in BUF], leaves
    // BUF and RESULT alone.
    bool DecodeBEIntN(algo::memptr &buf, i64 n, i128 &result);

    // N bytes as chars, accepting the same range of N as DecodeNBytes.
    bool DecodeNChars(algo::memptr &buf, i64 n, strptr &result);

    // zero-terminated string
    bool DecodeZeroterm(algo::strptr &buf, strptr &result);

    // zero-terminated string
    bool DecodeZeroterm(algo::memptr &buf, strptr &result);

    // UUID - raw bytes
    bool DecodeUuid(algo::memptr &buf, algo::Uuid &result);

    // -------------------------------------------------------------------
    // cpp/lib/algo/bin_encode.cpp
    //

    // VALUE as N bytes, a big-endian two's complement integer, the sign extended above the
    // low sixteen bytes; SignedByteWidth gives the fewest bytes that hold it.
    void EncodeBEIntN(algo::ByteAry &buf, i128 value, i64 n);

    // Return the fewest bytes, 1 to 16, that hold VALUE as a two's complement integer.
    i64 SignedByteWidth(i128 value);
    void EncodeBoolean(algo::ByteAry &buf, bool value);
    void EncodeU8(algo::ByteAry &buf, u8 value);
    void EncodeI8(algo::ByteAry &buf, i8 value);
    void EncodeBEU16(algo::ByteAry &buf, u16 value);
    void EncodeBEI16(algo::ByteAry &buf, i16 value);
    void EncodeBEU32(algo::ByteAry &buf, u32 value);
    void EncodeBEI32(algo::ByteAry &buf, i32 value);
    void EncodeBEU64(algo::ByteAry &buf, u64 value);
    void EncodeBEI64(algo::ByteAry &buf, i64 value);
    void EncodeLEU32(algo::ByteAry &buf, u32 value);
    void EncodeLEI32(algo::ByteAry &buf, i32 value);
    void EncodeLEU64(algo::ByteAry &buf, u64 value);
    void EncodeLEI64(algo::ByteAry &buf, i64 value);
    void EncodeBEF64(algo::ByteAry &buf, double value);
    void EncodeLEF32(algo::ByteAry &buf, float value);

    // Append to BUF the IEEE 754 half (float16) nearest to VALUE, little-endian, a tie to
    // the even half: sign, 5 bits of exponent, 10 of fraction.  A value at or past 65520,
    // where the halves end, becomes an infinity; NaN becomes a quiet NaN.
    void EncodeLEF16(algo::ByteAry &buf, double value);
    void EncodeLEF64(algo::ByteAry &buf, double value);

    // variable-length, continuation bit, u32
    void EncodeVLCLEU32(algo::ByteAry &buf, u32 value);

    // variable-length, continuation bit, i32, zigzag
    void EncodeVLCLEI32Z(algo::ByteAry &buf, i32 value);

    // variable-length, continuation bit, u64
    void EncodeVLCLEU64(algo::ByteAry &buf, u64 value);

    // variable-length, continuation bit, i64, zigzag
    void EncodeVLCLEI64Z(algo::ByteAry &buf, i64 value);

    // UUID - raw bytes
    void EncodeUuid(algo::ByteAry &buf, algo::Uuid &value);

    // -------------------------------------------------------------------
    // cpp/lib/algo/crc32.cpp -- Software-based CRC32
    //

    // IEEE 802.3/zlib CRC-32, table-driven; fixed regardless of build.
    u32 CRC32IEEE(u32 old, const u8 *data, size_t len);

    // Return the CRC-32 of BUF in the form zlib, gzip, PNG, S3 and Parquet store: CRC32IEEE
    // from all ones, inverted.
    u32 CRC32IEEEOf(algo::memptr buf);

    // Continue the CRC-32C of OLD over LEN bytes at DATA and return the new value, from a table.
    // It equals the CRC32 instruction's result, so builds without the instruction hash alike.
    u32 CRC32StepSw(u32 old, const u8 *data, size_t len);

    // FNV-1a 64-bit over LEN bytes at X, continuing from OLD; pass the offset
    // basis 14695981039346656037 to start a new hash.
    u64 Fnv1a64Step(u64 old, const u8 *x, size_t len);

    // FNV-1a 32-bit over LEN bytes at X, continuing from OLD; pass the offset
    // basis 2166136261 to start a new hash.
    u32 Fnv1a32Step(u32 old, const u8 *x, size_t len);

    // Return the MurmurHash2 (32-bit) of BUF with SEED, reading 4-byte blocks
    // little-endian; Kafka's default partitioner passes seed 0x9747b28c.
    u32 Murmur2(algo::memptr buf, u32 seed);

    // Return the XXH64 hash of BUF with SEED, as the reference xxHash and Go's
    // cespare/xxhash compute it, so a key hashed here matches one hashed there.
    u64 Xxh64(algo::memptr buf, u64 seed);

    // -------------------------------------------------------------------
    // cpp/lib/algo/decimal.cpp
    //

    // Normalize decimal, so mantissa does not contain tail 0
    void Decimal_Normalize(algo::Decimal &parent);

    // Try parse Decimal [+-][0-9]*[.][0-9]*
    // Stop after first non-conforming char, error if no digit has been met.
    bool TryParseDecimal(algo::StringIter &iter, algo::Decimal &result);

    // Print Decimal PARENT to STR: the mantissa scaled by its exponent (PrintScaled), with the
    // exponent's zeros after it when the exponent is positive.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Decimal_Print(algo::Decimal parent, algo::cstring &str); // dmmeta.cfmt:algo.Decimal.String

    // Read Decimal from string
    // bool Decimal_ReadStrptrMaybe(algo::Decimal &parent, algo::strptr in_str); // dmmeta.cfmt:algo.Decimal.String

    // Read TEXT, a decimal number ([-]digits[.digits]), as UNSCALED times 10^-SCALE, and
    // return whether it reads whole: a digit past SCALE other than a trailing zero, no digit,
    // a character the number does not take, a SCALE outside [0,MAX_SCALED_DIGIT], or an
    // unscaled value of more than MAXDIGIT significant digits (or MAX_SCALED_DIGIT) refuses,
    // so no digit is lost.  MAXDIGIT is the precision of a decimal type; a leading zero is no
    // digit of the value.
    bool ReadScaledMaybe(algo::strptr text, i32 scale, i32 maxdigit, i128 &unscaled);

    // Print UNSCALED times 10^-SCALE to OUT as a decimal number: SCALE digits after the point
    // and at least one before it, and no point when SCALE is 0 or less.  ReadScaledMaybe reads
    // the text back for a SCALE of 0 to MAX_SCALED_DIGIT; Decimal_Print prints every algo::Decimal
    // through it.
    void PrintScaled(i128 unscaled, i32 scale, algo::cstring &out);

    // Convert Decimal PARENT to double by printing it and parsing the text back, so the parser is
    // the one definition of what a decimal means, and libm's pow plays no part.
    double Decimal_GetDouble(algo::Decimal parent);

    // Convert double to Decimal
    void Decimal_SetDouble(algo::Decimal &parent, double value);

    // -------------------------------------------------------------------
    // cpp/lib/algo/file.cpp -- File functions
    //

    // Copy file FROM to file TO, creating the file if necessary
    // with mode MODE.
    // Throw exception on failure.
    void CopyFileX(strptr from, strptr to, int mode);

    // Read all bytes from IN_FD and copy them to OUT_FD, using read/write.
    // Return success status.
    bool CopyFd(Fildes in_fd, Fildes out_fd) __attribute__((nothrow));

    // Test whether FNAME refers to a valid filesystem entity (file, directory, or special file)
    // If FNAME is a soft link, then TRUE is returned even if the link points to
    // a non-existent location.
    bool FileObjectExistsQ(strptr fname) __attribute__((nothrow));

    // Test whether PATH is an existing directory
    bool DirectoryQ(strptr path) __attribute__((nothrow));

    // Test whether directory PATH grants search (execute) permission to the real user id.
    // Read permission is a separate bit and is not consulted.
    bool DirSearchableQ(strptr path) __attribute__((nothrow));

    // Test whether PATH is a mount point: a filesystem is mounted there, so PATH's device id differs
    // from its parent's.  PATH may end in a separator, which is stripped before taking the parent.
    bool MountpointQ(strptr path) __attribute__((nothrow));

    // Read the filesystem PATH resolves on: fill TOTAL, USED and AVAIL (unprivileged) in bytes, and
    // return the errno, 0 when it answered.  TOTAL stays zero for a filesystem reporting no blocks.
    // The call waits for the device, tens of seconds on a failing one, so no bounded pass may make it.
    int ReadVolSpace(strptr path, u64 &total, u64 &used, u64 &avail) __attribute__((nothrow));

    // Test if F refers to an existing regular file (i.e. not a special file or directory)
    bool FileQ(strptr fname) __attribute__((nothrow));

    // Test if FNAME refers to a path that can be opened and read as a stream of bytes:
    // a regular file, a FIFO/socket, a character/block device, or a /dev/fd/N pipe
    // produced by bash <(...) process substitution. Returns false for directories
    // and for paths that don't exist.
    bool FileLikeQ(strptr fname) __attribute__((nothrow));

    // Wrapper for c library realpath function.
    // On Windows: read path and expand all soft links along the way; Also eat ..'s.
    tempstr GetFullPath(strptr path) __attribute__((nothrow));

    // Return the real path of PATH, taken relative to the current directory unless
    // absolute, whether or not the file exists (realpath -m).  The walk goes one
    // component at a time, as the kernel's does: a link is followed to its target, a
    // dangling one included; .. takes the parent of the path resolved so far; a component
    // that does not exist is kept as named.  A check of a file about to be created (a
    // write's scope, the rules of its path) needs this, since GetFullPath answers empty
    // for it.  Return empty past 40 links, the kernel's bound, as a link loop has.
    tempstr GetFullPathMissing(strptr path) __attribute__((nothrow));

    // Delete file F.
    // Return success code.
    bool DeleteFile(strptr f) __attribute__((nothrow));

    // Remove everything up to and including the last slash in A,
    // and return that. This is equivalent to Pathcomp(A,"/RR");
    strptr StripDirName(strptr a) __attribute__((nothrow));

    // Strip last slash and everything after it in A,
    // and return that. This is equivalent to Pathcomp(A,"/RL");
    strptr GetDirName(strptr a) __attribute__((nothrow));

    // Recursively create directory S and all of its components with mode MODE.
    // Throw on failure when DO_THROW, else return success.
    // TODO: test on windows
    bool CreateDirRecurse(strptr s, bool do_throw = true, u32 mode = 0755);

    // Strip last component of a path.
    // If the path ends in a slash, the slash is stripped as well.
    // So, StripDirComponent("abcde/d/") -> abcde/
    // So, StripDirComponent("abcde/d") -> abcde/
    strptr StripDirComponent(strptr a) __attribute__((nothrow));

    // Combine paths A and B, placing a slash in the middle if necessary.
    // If B is already an absolute pathname, just return that.
    tempstr DirFileJoin(strptr a, strptr b) __attribute__((nothrow));

    // Remove pathname A with any extension stripped.
    // StripExt("abcd/e.txt") -> "abcd/e"
    // StripExt("abcd/e.txt/f") -> "abcd/e/f"
    strptr StripExt(strptr a) __attribute__((nothrow));

    // Return extension of pathname A, including the dot.
    // GetFileExt("abcd/e.txt") -> ".txt"
    // GetFileExt("abcd/e.txt/f") -> ""
    // This function is equivalent to Pathcomp(A,"/RR.RR")
    strptr GetFileExt(strptr a) __attribute__((nothrow));

    // Check if path PATH is an absolute pathname, meaning that it starts with / or ~
    // On windows, a second character : (e.g. c:\blah) also marks an absolute path.
    bool AbsolutePathQ(strptr path) __attribute__((nothrow));

    // Replace extension in pathname A with string B.
    tempstr ReplaceExt(strptr a, strptr b) __attribute__((nothrow));

    // Return current directory name.
    tempstr GetCurDir() __attribute__((nothrow));

    // Change current directory to DIR and return success status
    // errno is set as witih chdir() call
    bool SetCurDir(strptr in_dir) __attribute__((nothrow));

    // Calculate size of file referred to by FILENAME.
    // If file is not found or an error occurs, 0 is returned.
    i64 GetFileSize(strptr filename) __attribute__((nothrow));

    // Return size of file referred to by FD.
    // On error, return zero.
    i64 GetFileSize(Fildes fd) __attribute__((nothrow));

    // Strip extension from PATH, then strip directory name from PATH,
    // and return the remainder.
    // c.d      -> c
    // /a/b/c.d -> c
    strptr GetFileName(const strptr& path) __attribute__((nothrow));

    // F  ("a.txt","b") -> "b.txt";
    // F  ("a.txt","/b.jpg") -> "b.jpg.txt"
    tempstr ReplaceFileName(const strptr& a, const strptr& b);

    // Return modification time of file FILENAME
    // If file is not found or is not accessible, return 0.
    algo::UnTime ModTime(strptr filename);

    // Return the modification time of ST to the nanosecond.
    // Darwin names the field st_mtimespec, Linux st_mtim.
    algo::UnTime StatModTime(struct stat &st);

    // Set the access and modification times of file PATH to those of ST, to the
    // nanosecond; return false and leave errno when the call failed.
    // Darwin names the fields st_atimespec and st_mtimespec, Linux st_atim and st_mtim.
    bool SetFileTimeMaybe(strptr path, struct stat &st);

    // Rename FROM to TO only when TO does not exist, in one system call, so two
    // processes racing to create TO never overwrite each other; return false and
    // leave errno (EEXIST when TO exists).  Linux calls renameat2 with
    // RENAME_NOREPLACE, Darwin renamex_np with RENAME_EXCL; elsewhere a hard link
    // and an unlink of FROM give the same outcome, in two calls.
    bool RenameNoReplaceMaybe(strptr from, strptr to);

    // Flush to the device every file and folder written on the file system that
    // holds open file FD; return false and leave errno when it failed.  Linux
    // calls syncfs, one flush for the whole file system; elsewhere sync flushes
    // every file system.
    bool SyncFsMaybe(algo::Fildes fd);

    // Remove directory.
    // Return TRUE if operaiton succeeds
    // The function will fail if the directory is not empty. For that case,
    // use RemDirRecurse.
    bool RemDir(strptr name);

    // Destroy directory NAME, and any subdirectories.
    // If REMOVE_TOPMOST is specified, delete the directory as well,
    // (otherwise, only the contents are deleted).
    // If filesystem entry exists and is NOT a directory, return true.
    bool RemDirRecurse(strptr name, bool remove_topmost);

    // User-defined cleanup trigger for dir_handle field of ctype:algo.DirEntry
    //     (user-implemented function, prototype is in amc-generated header)
    // void dir_handle_Cleanup(algo::DirEntry &dir_entry); // dmmeta.ffunc:algo.DirEntry.dir_handle.Cleanup

    // Open file FILENAME with flags FLAGS, return resulting file descriptor
    // Possible flags:
    // write   -> open file for writing, create file if missing
    // if write is specified, and append is not, then file is truncated upon opening
    // append  -> open file in append mode (automatically sets 'write' flag)
    // in append mode the file is opened O_APPEND, so every write lands at its end
    // read    -> open flag in read-only mode
    // _throw  -> throw exception if an error occurs
    // NOTE: on NFS, O_APPEND is not atomic between clients, so two hosts appending to
    // one file can overwrite each other.
    algo::Fildes OpenFile(const strptr& filename, algo::FileFlags flags);

    // Write BYTES to file FD; throw on error.  A non-blocking FD may fail.
    void WriteFileX(Fildes fd, memptr bytes);

    // Set file position of FD to OFF
    // Return success status
    bool SeekFile(Fildes fd, i64 off);

    // Return current file position on FD; only the offset is returned, with no error code.
    i64 GetPos(Fildes fd);

    // Truncate file indicated by FD to size SIZE.
    // Return success status
    // TODO: Test on windows
    bool TruncateFile(Fildes fd, i64 size);

    // Allocate LEN bytes of backing store for file FD from OFFSET so no later store can fail for lack
    // of space; return 0 or the error number.  MODE is a fallocate mode (KEEP_SIZE keeps the length).
    // An EINTR is retried, and the range is taken a megabyte at a time so each retry moves forward,
    // because a tmpfs gives back everything an interrupted call took.  The answer is about space
    // alone: a signal never surfaces as an error.
    int AllocateFileSpace(algo::Fildes fd, int mode, i64 offset, i64 len);

    // Append the bytes of FD to OUT until a read returns no bytes, and return 0.  A partial read
    // is no end of file (a /proc file returns one), and a read that a signal interrupts (EINTR)
    // is made again.  Return the error number of a failed read (EAGAIN for a drained non-blocking
    // FD), or EFBIG once OUT holds more than MAX_N bytes; OUT keeps the bytes read before.
    int ReadToEnd(algo::Fildes fd, cstring &out, i64 max_n);

    // Create a pipe whose two ends already carry FLAGS, as Linux's pipe2 does.
    // FD receives the read end, then the write end.  Return 0, or -1 with errno set and
    // no descriptor left open.
    // Darwin's pipe2 exists only from macOS 27, and a build whose SDK declares it with a
    // lower deployment target refuses an unguarded call, so Darwin takes pipe then fcntl.
    // That leaves a window where a forking thread hands the child the write end, which
    // holds the reader open so a read never sees eof; the window shrinks to the two fcntl
    // calls below.  FLAGS takes O_CLOEXEC and O_NONBLOCK on both ends; any other bit fails
    // with EINVAL, because a dropped flag reopens the window.
    int Pipe2(int fd[2], int flags);

    // Return every byte of file FNAME, zero bytes included, or an empty string when
    // the file cannot be opened (FLAGS with algo_FileFlags__throw throws instead).
    // Read until a read returns no bytes, so a pipe or /proc file reads whole.
    const tempstr FileToBytes(const strptr& fname, algo::FileFlags flags = algo::FileFlags());

    // Return the text of file FNAME: its bytes (see FileToBytes) up to the first zero byte.
    // A /proc file is zero-terminated or zero-separated; a data file is read with FileToBytes.
    // Todo: test on windows
    const tempstr FileToString(const strptr& fname, algo::FileFlags flags = algo::FileFlags());

    // Read all bytes from IN_FD as a string; NUL characters appear in the string.
    // A non-blocking IN_FD ends at the first EAGAIN, and an error returns the data read before it.
    // TODO: add option to sanitize string
    const tempstr FdToString(Fildes in_fd) __attribute__((nothrow));
    algo::Fildes CreateReplacementFile(cstring &oldfname, cstring &newfname, int dfltmode);

    // Atomically UPDATE file FILENAME with STR through a tempfile when its contents differ, which
    // makes a new inode.  Throw nothing; check errno.  New files get mode DFLTMODE, replaced files keep theirs.
    // With CHECK_SAME false the file is always replaced, so its modification time moves.
    bool SafeStringToFile(const strptr& str, const strptr& filename, int dfltmode, bool check_same = true);
    bool SafeStringToFile(const strptr& str, const strptr& filename);

    // Report a file operation that failed with errno: print TAG to stderr, naming FILE, the decoded
    // errno, and COMMENT.  The caller decides how the failure affects the run.
    void PrerrFileFail(algo::strptr tag, algo::strptr file, algo::strptr comment);

    // Save STR to file FNAME, rewriting only when the contents differ.  A failed write is reported
    // to stderr under TAG with COMMENT; return success.  DFLTMODE is the mode of a new file.
    bool SaveFile(algo::strptr str, algo::strptr fname, algo::strptr tag, algo::strptr comment, int dfltmode = 0644);

    // Save STR to file FNAME as SaveFile does, but replace the file even when it holds STR.
    // Use it where something else reads the modification time of FNAME.
    bool SaveFileFresh(algo::strptr str, algo::strptr fname, algo::strptr tag, algo::strptr comment, int dfltmode = 0644);

    // Replace contents of file FILENAME with string STR.
    // If CHECK_SAME is specified, first compare contents and do not perform a write
    // if the contents are the same.
    // FLAGS may specify algo_FileFlags__throw, in which case an exception is thrown on error
    bool StringToFile(const strptr& str, const strptr& filename, algo::FileFlags flags = algo_FileFlags__throw, bool check_same = true);
    algo::Fildes OpenWrite(const strptr& filename, algo::FileFlags flags = algo::FileFlags());
    algo::Fildes OpenRead(const strptr& filename, algo::FileFlags flags = algo::FileFlags());

    // Write NWRITE bytes starting at START to file descriptor FILDES until all are written or an
    // error occurs; a non-blocking FILDES is spun on.  Return true if all bytes were written.
    bool WriteFile(algo::Fildes fildes, u8 *start, i64 nwrite);
    void Dir_curs_Next(Dir_curs &curs) __attribute__((nothrow));

    // Begin scanning files matching shell pattern PATTERN.
    void Dir_curs_Reset(Dir_curs &curs, strptr pattern) __attribute__((nothrow));
    bool Dir_curs_ValidQ(Dir_curs &curs) __attribute__((nothrow));
    algo::DirEntry &Dir_curs_Access(Dir_curs &curs) __attribute__((nothrow));

    // Set blocking mode on file descriptor FD to BLOCKING
    // Return result of FCNTL (0==success)
    int SetBlockingMode(Fildes fildes, bool blocking) __attribute__((nothrow));

    // Read soft link PATH and return its target as written; empty when PATH is no link.
    // GetFullPath resolves a link fully.
    tempstr ReadLink(strptr path);

    // Cores this process may run on: the affinity mask, falling back to the machine's online
    // count where the kernel refuses it.  A container or cpuset narrows what lscpu reports.
    i32 GetNcore();

    // Return how many jobs a tool runs at once on a machine of NCPU CPUs that many users
    // share: 4 for each tier of CPUs NCPU fills completely, the tiers taking 8, 16, 32, ...
    // CPUs, each twice the last, and never fewer than 4.  8 CPUs give 4, 24 give 8, 56 give 12.
    i32 GetSharedJobs(i32 ncpu);

    // Return the target of the /proc link PATH, such as /proc/<pid>/exe or /proc/<pid>/cwd,
    // or empty when it cannot be read.  A file or directory removed while a process holds it
    // makes the kernel read the link as "<path> (deleted)"; the answer is the path.
    tempstr ReadProcLink(strptr path);

    // Return the path of GNU timeout, for a process that narrows PATH to the system's directories:
    // /usr/bin/timeout on Linux, Homebrew coreutils' gtimeout on macOS, which has none; else
    // "timeout", which PATH resolves.
    tempstr GnuTimeoutPath();

    // Return the path of the binary this process is running, symlinks resolved; empty only where
    // the kernel refuses to say.  Linux reads /proc/self/exe, Darwin resolves _NSGetExecutablePath,
    // and argv[0] is the last resort.  A binary installed over the running one makes the Linux link
    // read "<path> (deleted)"; the answer is the path, which names the binary installed there now.
    tempstr GetExePath();

    // Return the license that the header of the file at PATH names on a "License: <license>" line
    // after the comment leader within its first twenty lines, or the empty string.  A line with a
    // letter, digit or underscore before "License:" is prose and names none.
    tempstr GetHeaderLicense(strptr path);

    // -------------------------------------------------------------------
    // cpp/lib/algo/fmt.cpp -- Print to string / Read from string
    //

    // Return the quote character that ssim needs for VALUE, or NUL for none.
    char PickSsimQuoteChar(strptr value);

    // Read time from STR to ROW and return success; on failure ROW is unchanged.
    // An empty STR is the unset value and reads as the zero time.  Formats:
    // %Y-%m-%dT%T, %Y-%m-%d %T, %Y/%m/%d %T, %Y-%m-%d, %Y/%m/%d, where %T is
    // %H:%M:%S.%X and %X is the nanosecond part.
    // A trailing ISO 8601 zone (Z or an offset like -04:00) converts the time to UTC.
    // A time with no zone is local; a repeated local time reads as its first pass,
    // and a skipped one reads with the offset in force before the jump.
    //     (user-implemented function, prototype is in amc-generated header)
    // bool UnTime_ReadStrptrMaybe(algo::UnTime &row, algo::strptr str); // dmmeta.cfmt:algo.UnTime.String

    // Read duration from STR to ROW and return success.  An empty STR reads as a zero
    // duration; any other unreadable string fails and leaves ROW unchanged.
    // bool UnDiff_ReadStrptrMaybe(UnDiff &row, algo::strptr str); // dmmeta.cfmt:algo.UnDiff.String
    // bool UnixTime_ReadStrptrMaybe(algo::UnixTime &row, algo::strptr str); // dmmeta.cfmt:algo.UnixTime.String
    // bool cstring_ReadStrptrMaybe(algo::cstring &row, algo::strptr str); // dmmeta.cfmt:algo.cstring.String

    // Parse URL string STR to OUT.  Format:
    // protocol://user:password@somehost:port<-source_interface/dir1/dir2
    // A Windows path like file://c:/dir/dir2 keeps c: in the pathname, not as a username.
    // bool URL_ReadStrptrMaybe(URL &out, algo::strptr str); // dmmeta.cfmt:algo.URL.String
    // bool Ipmask_ReadStrptrMaybe(Ipmask &row, algo::strptr str); // dmmeta.cfmt:algo.Ipmask.String
    void Ptr_Print(void *ptr, algo::cstring &out);

    // pads with zeros on the left so that at least 'atleast' characters are output.
    void i64_PrintPadLeft(i64 num, algo::cstring &out, int atleast);

    // Transfer number SRC to OUT with commas between groups of 3 digits: 4567.3 -> 4,567.3
    void strptr_PrintWithCommas(strptr src, algo::cstring &out);

    // Remove trailing zeros after the dot from number STR, and a bare trailing '.' or
    // '-'.  An all-zero result becomes "0"; a string with no dot is unchanged.
    // Examples: 12345.000 -> 12345; -0.0 -> -0; .0 -> 0.
    // STR is edited in place, so it takes no compile-time constants.
    // BEWARE: this converts 1e+60 to 1e+6.
    void strptr_TrimZerosRight(strptr &str);

    // Print D to OUT in the fewest digits that read back as D (std::to_chars): in fixed notation
    // when FIXED (0.000125; 1e21 as 1000000000000000000000), else in scientific notation with a
    // signed exponent of at least two digits (1.25e-04, 1e+21); NaN and the infinities as nan,
    // inf and -inf.
    void double_PrintShortest(double d, algo::cstring &out, bool fixed);

    // Print D to OUT with PRECISION digits after the point.  OMIT_ZEROS drops
    // trailing zeros that are safe to drop; COMMAS groups digits by 3.
    void double_PrintPrec(double d, algo::cstring &out, int precision, bool omit_zeros, bool commas);

    // Print string, replacing '_x' with 'X', and capitalizing first word.
    void strptr_PrintCamel(algo::strptr str, algo::cstring& out);

    // Convert CamelCase STR to lower_under in OUT.  A run of caps gets one leading
    // underscore and a leading cap gets none: "SymbolID" -> "symbol_id", "BBOPrice" -> "bboprice".
    void strptr_PrintLowerUnder(algo::strptr str, algo::cstring &out);

    // Output string STR to OUT changing all characters to uppercase.
    void strptr_ToUpper(algo::strptr str, algo::cstring& out);
    void u128_PrintHex(u128 value, algo::cstring &out, bool prefix);

    // Append the bytes of BYTES to OUT as lowercase hex, two digits a byte, high nibble first.
    void memptr_PrintHex(algo::memptr bytes, algo::cstring &out);
    void u64_PrintHex(u64 value, algo::cstring &out, int atleast, bool prefix,  bool caps);

    // Print VALUE to OUT as 0x-prefixed hex of at least ATLEAST characters.
    void u64_PrintHex(u64 value, algo::cstring &out, int atleast);

    // Print VALUE to OUT as hex of at least ATLEAST characters, with 0x if PREFIX.
    void u64_PrintHex(u64 value, algo::cstring &out, int atleast, bool prefix);

    // Print C as an escaped C++ character literal in single quotes.
    void char_PrintCppSingleQuote(int c, algo::cstring &out);

    // Print C for use inside an XML string, escaped where its meaning would change.
    void char_PrintXml(char c, algo::cstring &out, bool quoted);

    // Print NAME to OUT as a TeX identifier: digits become letters (0 -> zero) and
    // other non-identifier characters are squashed.
    void strptr_PrintTexIdent(strptr name, algo::cstring &out);

    // Print STR to OUT, escaping the TeX mode-switch characters _, #, &, $.
    void strptr_PrintTexString(strptr str, algo::cstring &out);

    // Append C to OUT as HTML text: a character HTML reserves becomes its entity.
    // Every HTML page of the tree escapes its text through here, so a `<` that arrives
    // as data never leaves as markup.  An XML document uses char_PrintXml, whose
    // apostrophe entity HTML 4 lacks.
    void char_PrintHtml(char c, algo::cstring &out);

    // Append TEXT to OUT as HTML text, each character through char_PrintHtml.  The
    // result is safe both between tags and inside a quoted attribute value.
    void strptr_PrintHtml(algo::strptr text, algo::cstring &out);

    // Print string using XML rules.
    void strptr_PrintXml(algo::strptr s, algo::cstring &out, bool quoted);

    // Append N instances of character C to string OUT.
    void char_PrintNTimes(char c, algo::cstring &out, int n);
    void strptr_PrintAligned(algo::strptr str, algo::cstring &out, int nplaces, algo::TextJust align, char c);
    //     (user-implemented function, prototype is in amc-generated header)
    // void cstring_Print(algo::cstring &row, algo::cstring &str); // dmmeta.cfmt:algo.cstring.String

    // A short text that fits the room left, from outside STR, is copied in place, since most
    // appends are a few characters and two calls cost more than the copy; else ch_Addary appends
    // it (and refuses an alias).
    void strptr_Print(const algo::strptr &row, algo::cstring &str);

    // Append a space unless the string already ends with a space
    void  MaybeSpace(cstring &str);

    // Print VALUE*100 with PREC decimals: double_PrintPercent(0.334, str, 1) -> "33.4%"
    void double_PrintPercent(double value, algo::cstring &str, int prec);
    //     (user-implemented function, prototype is in amc-generated header)
    // void i32_Range_Print(algo::i32_Range r, algo::cstring &o); // dmmeta.cfmt:algo.i32_Range.String

    // Print ROW as an integer-range list: comma-separated items, each a value (7) or
    // an inclusive span (4-7), as cpu and node lists write them; i32_Range is half-open.
    // Items print in array order with no sorting or merging, because where a list
    // states a preference the order is the meaning.
    // void I32RangeAry_Print(algo::I32RangeAry &row, algo::cstring &str); // dmmeta.cfmt:algo.I32RangeAry.String

    // Read the integer-range-list notation into PARENT, replacing its contents.
    // Return false on malformed input and leave PARENT empty.
    // Values are non-negative because the span separator is the same character as a
    // minus sign.  An empty string is an empty list ("no opinion"); a trailing comma is
    // accepted; an empty item between two commas is not.
    // bool I32RangeAry_ReadStrptrMaybe(algo::I32RangeAry &parent, algo::strptr in_str); // dmmeta.cfmt:algo.I32RangeAry.String
    void double_PrintWithCommas(double value, algo::cstring &str, int prec);

    // ignore:bigret
    algo::cstring double_PrintWithCommas(double value, int prec);

    // Print scaled decimal.
    // VALUE           integer value
    // SCALE           log10 to get the real value: real value = value / pow(10,scale)
    // BUF             target buffer, large enough
    // FIXED           if true, print exactly SCALE characters after the decimal point
    // RETURN          number of characters printed.
    // Example: u64_FmtBufDec(1230, 3, .., true) -> "1.230"; with false -> "1.23"
    u32 u64_FmtBufDec(u64 num, int scale, u8 *buf, bool fixed);
    u32 u64_FmtBufDec(u64 num, int scale, u8 *buf);

    // Print TIME to STR according to SPEC.  Controls:
    // %Y 4-digit year; %y 2-digit year; %B long month; %b short month; %a weekday name;
    // %m 2-digit month; %d day (at least 2 digits, or WIDTH); %.X set width;
    // %I 12-hour; %H 24-hour; %M minute; %S second; %T is %H:%M:%S.%.9X;
    // %X fraction of a second per width; %x milliseconds; %- sign if negative; %% a %.
    void TimeStruct_Print(const TimeStruct &time, algo::cstring &str, const algo::strptr &spec);
    //     (user-implemented function, prototype is in amc-generated header)
    // void Tuple_Print(algo::Tuple &row_, algo::cstring &str); // dmmeta.cfmt:algo.Tuple.String
    // void Bool_Print(algo::Bool row, algo::cstring &str); // dmmeta.cfmt:algo.Bool.String
    // void UnDiff_Print(UnDiff row, algo::cstring &str); // dmmeta.cfmt:algo.UnDiff.String
    // void UnixDiff_Print(UnixDiff row, algo::cstring &str); // dmmeta.cfmt:algo.UnixDiff.String

    // Print ROW to STR as local ISO 8601 date and time and the zone's offset, so the
    // text reads back to ROW on every host.  The zero time is the unset value and prints
    // as the empty string, which UnTime_ReadStrptrMaybe reads back as zero.
    // void UnTime_Print(algo::UnTime row, algo::cstring &str); // dmmeta.cfmt:algo.UnTime.String

    // Print ROW to STR as local date and time and the zone's offset, so the text reads
    // back to ROW on every host.  The zero time is the unset value and prints as the
    // empty string, which UnixTime_ReadStrptrMaybe reads back as zero.
    // void UnixTime_Print(algo::UnixTime row, algo::cstring &str); // dmmeta.cfmt:algo.UnixTime.String
    void UnTime_PrintSpec(UnTime t, algo::cstring &out, const algo::strptr &spec);
    void UnixTime_PrintSpec(UnixTime t, algo::cstring &out, const algo::strptr &spec);
    void UnDiff_PrintSpec(UnDiff   t, algo::cstring &out, const algo::strptr &spec);
    void UnixDiff_PrintSpec(UnixDiff t, algo::cstring &out, const algo::strptr &spec);
    //     (user-implemented function, prototype is in amc-generated header)
    // void Ipmask_Print(algo::Ipmask row, algo::cstring &str); // dmmeta.cfmt:algo.Ipmask.String

    // Decode error using algo_lib table of decoders
    // void Errcode_Print(algo::Errcode row, algo::cstring &str); // dmmeta.cfmt:algo.Errcode.String

    // Append STR to OUT as a CSV field.  QUOTE 0 picks the quote automatically; any
    // other value forces that quote.  The quote doubles as its own escape.
    void strptr_PrintCsv(algo::strptr str, algo::cstring &out, char quote);

    // Print CSV field, auto-determine quotes
    void strptr_PrintCsv(algo::strptr str, algo::cstring &out);
    //     (user-implemented function, prototype is in amc-generated header)
    // void URL_Print(algo::URL &url, algo::cstring &str); // dmmeta.cfmt:algo.URL.String

    // Append STR to OUT, and pad remainder with character FILL
    void strptr_PrintPadRight(algo::strptr str, algo::cstring &out, int nplaces, char fill);

    // Append STR to OUT, and pad remainder with space characters
    void strptr_PrintPadRight(algo::strptr str, algo::cstring &out, int nplaces);

    // Append STR to OUT, padding start with character FILL
    void strptr_PrintPadLeft(algo::strptr str, algo::cstring &out, int nplaces, char fill);

    // Append STR to OUT, padding start with spaces.
    void strptr_PrintPadLeft(algo::strptr str, algo::cstring &out, int nplaces);

    // Append STR to OUT as an SQL string with quote character Q.  Escapes backslash,
    // NUL, \n, \r, \t, and Q by doubling (MariaDB and T-SQL compatible).
    void strptr_PrintSql(algo::strptr str, algo::cstring &out, char q);

    // Append STR to OUT as an SQL string in single quotes, escaped by strptr_PrintSql.
    void strptr_PrintSql(algo::strptr str, algo::cstring &out);

    // Append STR to OUT as a MySQL identifier in backticks, each backtick doubled.  A
    // backslash is literal inside an identifier, so the backtick is the one byte escaped.
    void strptr_PrintSqlIdent(algo::strptr str, algo::cstring &out);

    // Return the index of the first ? in QUERY outside a quoted literal or identifier,
    // or -1 when there is none.  A ' or " literal takes backslash escapes as MySQL reads
    // them; a doubled quote closes and reopens the region, so it needs no special case.
    // A bound value is quoted, so a ? inside one is never found as the next parameter.
    int FindSqlParam(algo::strptr query);
    //     (user-implemented function, prototype is in amc-generated header)
    // void Attr_Print(algo::Attr &attr, algo::cstring &str); // dmmeta.cfmt:algo.Attr.String
    // bool Attr_ReadStrptrMaybe(algo::Attr &parent, algo::strptr in_str); // dmmeta.cfmt:algo.Attr.String

    // Print VALUE for parsing with Tuple: as-is when it needs no quotes, else in the
    // quote type that needs less escaping, via char_PrintCppEsc.  Empty prints as "".
    void PrintAttrSpace(cstring &str, algo::strptr name, const strptr &value);
    void ListSep_Print(const algo::ListSep &t, algo::cstring &str);

    // Copy B to TO using ORIG as a case template: ("AbcD", to, "somestring") -> "SomEstring"
    void strptr_PrintCopyCase(const algo::strptr &orig, algo::cstring &to, const algo::strptr &b);

    // Read ROW from S, the reader the generated Tuple cfmt calls.
    //     (user-implemented function, prototype is in amc-generated header)
    // bool Tuple_ReadStrptrMaybe(Tuple &row, algo::strptr s); // dmmeta.cfmt:algo.Tuple.String

    // Parse the name-value attrs of STR into TUPLE, emptying its head and attrs first.
    // ATTRONLY: append every attr to ATTRS; otherwise the first attr becomes HEAD.
    // Parsing stops at the first '#' outside a quoted value.
    // Return FALSE on an unterminated string or other bad data.
    bool Tuple_ReadStrptr(algo::Tuple &tuple, strptr str, bool attronly);

    // Built-in read function for AMC and the basis for reading tuples: scan S for an
    // identifier or quoted string into OUT.  Return FALSE when malformed (unterminated string).
    // A quoted string's runs of plain characters (no quote, backslash or newline) go into
    // OUT a run at a time, so a long value costs a scan and a copy, not a call per byte.
    bool cstring_ReadCmdarg(cstring &out, algo::StringIter &S, bool is_value);

    // Split CMDLINE into argv-style words in OUT: bare token, "-opt" or "-opt:value",
    // with quoted ("...", '...', $'...') segments unescaped into owned storage.  It
    // inverts <cmd>_ToCmdline.  <cmd>_ReadArgv then interprets dashes, colons and NArgs.
    void CmdlineToArgv(algo::strptr cmdline, algo::StringAry &out);

    // Read Charset LHS from a list of chars; each character is added to the bitset.
    void Charset_ReadStrptrPlain(algo::Charset &lhs, strptr desc);
    //     (user-implemented function, prototype is in amc-generated header)
    // bool Charset_ReadStrptrMaybe(algo::Charset &lhs, strptr rhs); // dmmeta.cfmt:algo.Charset.String

    // Print STR to OUT in a way that's acceptable as input for bash.
    void strptr_PrintBash(strptr str, algo::cstring &out);

    // Escape S according to bash rules and return result
    tempstr strptr_ToBash(strptr str);

    // Print STR to OUT as one word that every POSIX shell reads back as STR:
    // dash, the /bin/sh of a Claude Code hook, as well as bash.  A string of
    // quote-safe characters is printed bare.  Any other string goes in single
    // quotes, which keep every byte but the single quote; each single quote is
    // printed as '\''.
    void strptr_PrintSh(strptr str, algo::cstring &out);

    // Escape S according to ssim rules and return result
    tempstr strptr_ToSsim(strptr str);

    // Return STR as one positional word of a tuple or a command line: in ssim form
    // (strptr_ToSsim), and quoted also when it holds a ':', which the tuple reader
    // otherwise reads as the end of an attribute name.  Both the tuple reader and the
    // argv reader (CmdlineToArgv) then read the word back as STR.  A command reads a word
    // that starts with a dash as an option, quoted or not, so a caller splicing a relative
    // path that starts with one writes it as ./<path>.
    tempstr strptr_ToSsimWord(strptr str);

    // Encode STR as a URI component.  Before '?' use PLUS=false (no '+' for space).
    void strptr_PrintUri(strptr str, algo::cstring &out, bool plus);

    // Print string, escaping characters in a way suitable for graphviz dot format
    void strptr_PrintDot(strptr s, algo::cstring &out);

    // print binary octet string as hex
    //     (user-implemented function, prototype is in amc-generated header)
    // void Signature_Print(algo::Signature &signature, algo::cstring &out); // dmmeta.cfmt:algo.Signature.String

    // TRUE when SIGNATURE is the zero digest, which an absent signature reads as.
    // A party that states no signature makes no claim, so comparisons ask this first.
    bool NullSignatureQ(const algo::Signature &signature);
    //     (user-implemented function, prototype is in amc-generated header)
    // bool Signature_ReadStrptrMaybe(algo::Signature &signature, algo::strptr str); // dmmeta.cfmt:algo.Signature.String

    // Return the length of the valid UTF-8 sequence at POS in S, or 0 for an invalid
    // lead byte or an incomplete or malformed sequence.  Rejects bad continuation
    // bytes, overlong encodings, UTF-16 surrogates and codepoints above U+10FFFF.
    int Utf8SeqLen(strptr s, int pos);

    // Write C to OUT with C++ escapes.  QUOTE_CHAR also gets escaped.
    void char_PrintCppEsc(char c, algo::cstring &out, char quote_char);

    // Print STR to OUT as a C++ string in QUOTE_CHAR quotes, escaped by char_PrintCppEsc.
    void strptr_PrintCppQuoted(algo::strptr str, algo::cstring &out, char quote_char, bool multiline = false);

    // Append TEXT to OUT so that a terminal shows it and acts on none of it.  A control
    // byte other than tab and newline, DEL, a C1 control in UTF-8 (U+0080-U+009F) and a
    // byte of no valid UTF-8 sequence are written as \xHH; the rest is copied.  With SGR
    // set, the color codes FTxttbl_Print writes pass through, so a table keeps its color.
    // Every log line and table cell of a tool that called EscapeTerm goes through here; a binary
    // record format no escape may change goes only to a pipe or a file: its tool refuses a terminal.
    void strptr_PrintTerm(algo::strptr text, algo::cstring &out, bool sgr);

    // Print STR as a C++ string to OUT.
    void strptr_PrintCpp(algo::strptr str, algo::cstring &out);

    // Print STR to OUT as an SSIM key/value, quoted only when it holds a character
    // outside the safe set a-zA-Z0-9_;&*^%$@.!:,+/-
    void strptr_PrintSsim(algo::strptr str, algo::cstring &out);

    // Begin append key/value to string LHS
    int BeginKeyval(cstring &lhs, const strptr &name);

    // End append key/value to string LHS
    cstring &EndKeyval(cstring &lhs, int start);

    // Append key-value pair NAME:VALUE to string STR
    void PrintAttr(cstring &str, const algo::strptr &name, const strptr &value);

    // Append NAME:VALUE to STR and empty VALUE (used by amc).
    void PrintAttrSpaceReset(cstring &str, const algo::strptr &name, algo::cstring &value);

    // Append NAME:VALUE to STR and empty VALUE (used by amc).
    void PrintAttrSpaceReset(cstring &str, const char *name, algo::cstring &value);

    // Convert VALUE (0 <= VALUE < 100000000) to a little-endian u64 string whose first
    // byte is the MSB; add 0x3030303030303030 to get ASCII.  Use u32_FmtBufSmall or
    // u64_FmtBuf instead.
    u64 u32_CvtLestr8Small(u32 value);

    // Write VALUE (0 <= VALUE < 100000000) to BUF, which must be big enough, and
    // return the string length.
    u32 u32_FmtBufSmall(u32 value, u8 *buf);

    // Write VALUE to BUF, which must be big enough, and return the string length.
    u32 u64_FmtBuf(u64 value, u8 *buf);

    // Write VALUE to BUF, which must be big enough, and return the string length.
    u32 u32_FmtBuf(u32 value, u8 *buf);
    u64 aParseNum16(strptr s, u32 &ok);

    // STR         little-endian string up to 2 chars in length
    // LEN         length of STR
    // RESULT      value of hex number encoded in STR
    // RETURN      number of characters to skip (0 - unsuccessful)
    int ParseHex2(u32 str, int len, u8 &result);

    // STR        little-endian string up to 4 chars
    // LEN        length of STR
    // RESULT     Octal value encoded in str
    // RETURN     number of characters to skip (0 - unsuccessful)
    int ParseOct3(u32 str, int len, u8 &result);
    u32 ParseNum4(u32 x, u32 len, u32 &ok);
    u32 ParseNum8(u64 x, u32 len, u32 &ok);

    // Append to STR an acr pattern that matches VALUE alone, with a backslash before
    // each operator character.
    void strptr_PrintRegxAcr(algo::strptr value, algo::cstring &str);
    //     (user-implemented function, prototype is in amc-generated header)
    // void WDiff_Print(algo::WDiff row, algo::cstring &str); // dmmeta.cfmt:algo.WDiff.String
    // void WTime_Print(algo::WTime row, algo::cstring &str); // dmmeta.cfmt:algo.WTime.String
    // bool WDiff_ReadStrptrMaybe(algo::WDiff &parent, algo::strptr in_str); // dmmeta.cfmt:algo.WDiff.String
    // bool WTime_ReadStrptrMaybe(algo::WTime &parent, algo::strptr in_str); // dmmeta.cfmt:algo.WTime.String
    void u64_PrintBase32(u64 k, algo::cstring &str);
    //     (user-implemented function, prototype is in amc-generated header)
    // void Uuid_Print(algo::Uuid &parent, algo::cstring &str); // dmmeta.cfmt:algo.Uuid.String
    // bool Uuid_ReadStrptrMaybe(algo::Uuid &parent, strptr str); // dmmeta.cfmt:algo.Uuid.String

    // print bytes in hex e.g: 00 01 ff
    // void memptr_Print(algo::memptr parent, algo::cstring &str); // dmmeta.cfmt:algo.memptr.String
    // void ByteAry_Print(algo::ByteAry &parent, algo::cstring &str); // dmmeta.cfmt:algo.ByteAry.String

    // Format a count with SI suffix K/M/G/T (1K=1000): two decimals, bare below 1000.
    // NUMERIC prints the raw u64.  Otherwise values >= (1<<62) print as "inf", which
    // ParseSize accepts.
    void u64_PrintSize(u64 val, algo::cstring &out, bool numeric = false);
    tempstr SizeToStr(u64 val, bool numeric = false);

    // Format a nanosecond count with ns/us/ms/s suffix (one decimal place).
    void u64_PrintNsec(u64 val, algo::cstring &out, bool numeric = false);
    tempstr NsecToStr(u64 val, bool numeric = false);

    // Format a Hz count with KHz/MHz/GHz suffix, one decimal.  Sub-KHz values keep
    // the "KHz" suffix.
    void u64_PrintHz(u64 val, algo::cstring &out, bool numeric = false);
    tempstr HzToStr(u64 val, bool numeric = false);

    // Format a count of items as a signed i64 with no SI scaling.  The (1<<62)
    // sentinel prints as "inf" ("go on indefinitely"); negative counts print as-is
    // ("N off the end").  NUMERIC always prints the raw integer.
    void i64_PrintCount(i64 val, algo::cstring &out, bool numeric = false);
    tempstr CountToStr(i64 val, bool numeric = false);

    // Parse a signed count; "-1" means one off the end.  Accepts "inf" (1<<62) and
    // any i64.  No-throw.
    i64 ParseCount(algo::strptr str, i64 dflt = 0);

    // Parse "<number>[K|M|G|T]" (decimal SI, lower case accepted) into a double, so a
    // fraction such as a rate of 0.5 a second holds; DFLT for text that is no such number or
    // is negative.  "inf" is (1<<62).  No-throw.
    double ParseSizeD(algo::strptr str, double dflt = 0);

    // Parse "<number>[K|M|G|T]" (decimal SI, lower case accepted) into a u64, the
    // fraction dropped; DFLT for text ParseSizeD does not read.  "inf" is (1<<62).
    // No-throw.
    u64 ParseSize(algo::strptr str, u64 dflt = 0);

    // Parse "<number>[ns|us|ms|s]" into a u64 nanosecond count.  No-throw.
    u64 ParseNsec(algo::strptr str, u64 dflt = 0);

    // Parse "<number>[Hz|kHz|KHz|MHz|GHz]" into a u64 Hz count.  No-throw.
    u64 ParseHz(algo::strptr str, u64 dflt = 0);

    // read bytes in hex e.g: 00 01 ff
    //     (user-implemented function, prototype is in amc-generated header)
    // bool ByteAry_ReadStrptrMaybe(algo::ByteAry &parent, strptr str); // dmmeta.cfmt:algo.ByteAry.String

    // Replace each <placeholder> in TEXT with a value, so validation reaches every flag behind
    // it; a shell lexer would read `<` as a redirect and the closing `>` ends the command.  A
    // placeholder may hold blanks between words (<partition stream>); a blank right inside
    // either bracket, or a word inside that a command would hold (|, ;, &, an option), makes
    // the text a redirect.
    tempstr SubstPlaceholder(algo::strptr text);

    // -------------------------------------------------------------------
    // cpp/lib/algo/landlock.cpp -- Landlock: confine a process's file access
    //

    // Return a Landlock ruleset that handles every file right this kernel's
    // Landlock knows, and set ALL to those rights; with NET it also handles TCP
    // bind and connect, which no rule grants, so the confined processes bind and
    // connect no TCP port.  The attribute is three u64 words: a kernel before
    // version 4 is passed the first only, one before version 6 the first two.
    // Return -1, with errno set, when the kernel or its seccomp profile offers no
    // Landlock, or NET asks for TCP rights a kernel before version 4 lacks
    // (EOPNOTSUPP).
    int LandlockCreate(u64 &all, bool net);

    // Return the rights of ACCESS that Landlock grants on a file, as opposed to a
    // directory: execute, write, read, truncate and device ioctl (Landlock 5).
    u64 LandlockFileAccess(u64 access);

    // Add to the Landlock ruleset RULESET a rule granting ACCESS beneath PATH, and
    // return true; skip an empty or missing PATH.  A PATH that is no directory takes
    // only the file rights of ACCESS (LandlockFileAccess).  Return false, with errno set, when the
    // kernel refuses the rule.
    bool LandlockAllowMaybe(int ruleset, algo::strptr path, u64 access);

    // Confine this process and every process it starts later to the Landlock
    // ruleset RULESET, close RULESET, and return true.  Return false, with errno
    // set, when the kernel refuses.  The process must hold no_new_privs or
    // CAP_SYS_ADMIN; this function sets no_new_privs.
    bool LandlockRestrictMaybe(int ruleset);

    // Add to this process and every process it starts later one seccomp filter
    // that allows every system call, and return true.  The filter limits nothing:
    // it is a mark no process can remove, which /proc/<pid>/status counts as
    // Seccomp_filters, and credd refuses a peer that holds more filters than the
    // daemon and no_new_privs (a sandbox an unprivileged process made).  The process
    // must hold no_new_privs (LandlockRestrictMaybe sets it).  Return false, with
    // errno set, when the kernel refuses.
    bool SeccompMarkMaybe();

    // -------------------------------------------------------------------
    // cpp/lib/algo/lib.cpp -- Main file
    //

    // Run CMD under bash and return its stdout.  A command printing more than
    // MAX_OUTPUT bytes (default 16MB, a runaway guard) is killed and the output is
    // empty.  Without FAIL_OK, that case and a command that cannot start or exits
    // nonzero fail the call.  ECHO prints CMD first.  OUT_STATUS, if non-NULL, receives
    // the child's raw wait status (0 for an empty command).
    tempstr SysEval(strptr cmd, FailokQ fail_ok, int max_output = 1 << 24, bool echo = false, int *out_status = NULL);

    // Run CMD with system() and return the status code.
    // FAIL_OK: if true, a failing command throws.  DRY_RUN: print CMD without running.
    // ECHO: print CMD (always printed in verbose mode).
    int SysCmd(strptr cmd, FailokQ fail_ok = FailokQ(true), DryrunQ dry_run = DryrunQ(false), EchoQ echo = EchoQ(false));

    // Return the command that runs the toolchain BIN, taken from environment variable
    // ENVVAR where that is set and from the path otherwise, or an empty string when BIN
    // is nowhere.  A toolchain installed off the path is what the variable is for.  A
    // test of a client in another language (Go, Rust) runs only where its toolchain is.
    tempstr NativeTool(strptr envvar, strptr bin);

    // Return GO, the command that runs the Go toolchain as algo::NativeTool finds it, with
    // Go's build cache set to build/gocache of the current directory, as cargo's target
    // dir is build/cargo: a test of the Go client writes inside the tree alone.  An empty
    // GO, a host with no Go toolchain, stays empty.
    tempstr GoCmd(strptr go);

    // Return a human-readable description of STATUS as returned by wait() / waitpid()
    tempstr DescribeWaitStatus(int status);

    // Convert wait()/waitpid() STATUS into a process exit code.  A raw status is not
    // an exit code: exit(N) yields N<<8, whose low eight bits are zero, so a failure
    // would read as success.  An exited child yields its exit code, a signal-killed
    // child yields 128 plus the signal, and any other status yields 1.
    int WaitStatusToExitCode(int status);

    // Return the signal that killed the child with wait status STATUS, or 0.
    int WaitStatusToSignal(int status);

    // The Throw variants keep setup instructions out of the execution path to avoid
    // polluting the instruction cache.
    void Throw(strptr text, Errcode err) __attribute__((noreturn));
    void Throw() __attribute__((noreturn));
    Attr* attr_Find(Tuple &tuple, strptr name, int occurence = 0);
    strptr attr_GetString(Tuple &T, strptr name, strptr dflt = strptr());

    // Append new attribute with specified name and value.
    void attr_Add(Tuple &T, strptr name, strptr value);

    // Update atribute if exists, otherwise create new one
    void attr_Set(Tuple &T, strptr name, strptr value);

    // Call sleep/usleep, giving up MS milliseconds
    void SleepMsec(int ms);

    // Reeturn Errcode corresponding to a UNIX error code VAL
    Errcode FromErrno(i64 val);

    // Return the Errcode for namespace NS and code VAL.  The namespace needs a decoder
    // function (decode_Call(*errns_Find(ns), val)).
    Errcode MakeErrcode(algo::Errns ns, i64 val);
    i64 I64Power10(u32 power);

    // Copy bytes from one location to another in blocks of 16 bytes.
    void StreamFromToB16(void *from, void *to, u32 n);
    void CopyFromToB16(void *from, void *to, u32 n);

    // SSE fast exponentiation after http//nic.linotune.com/pubs/Schraudolph99.pdf.
    // It goes bad at y < -709 and has a steady relative error of about 2%.
    double ExpFast(double y);

    // Lock all present and future allocated bytes in physical memory.  Return success;
    // errno has details.
    bool LockAllMemory();
    void SetupExitSignals(bool sigint = true);

    // Install HANDLER for SIGTERM, SIGINT and SIGHUP, all masked while it runs.  Use
    // it where the process must release children or shared memory before exit.
    void SetupTeardownSignal(void (*handler)(int));

    // Install the SIGHUP handler that only sets algo_lib::_db.hup.  A supervised daemon
    // reads the flag between units of work it must not interrupt and exits 0 there.
    // SA_RESTART keeps its reads and waits from failing with EINTR.
    // A parent may block SIGHUP (a Claude Code session starts every command so), and the
    // mask survives fork and exec, so the hangup would never arrive and the supervisor
    // would kill the daemon mid-work.  The call therefore also unblocks SIGHUP.
    void SetupHangupSignal();
    const tempstr GetHostname();
    const tempstr GetDomainname();

    // Return a pseudorandom double uniform over [0, SCALE], from the C library's
    // deterministic random().  Fit for test data and jitter, never for a secret.
    double double_WeakRandom(double scale);

    // Return a pseudorandom i32 over [0, MODULO) from the weak generator of
    // double_WeakRandom, folded by %, so unless MODULO divides 2^31 low residues come up
    // slightly more often.  A MODULO of one or less yields zero.
    i32 i32_WeakRandom(i32 modulo);

    // Return VALUE through the SplitMix64 finalizer: a bijection of u64 that spreads every
    // input bit over every output bit, so ids or seeds that come from a counter look random.
    // A caller that mixes a counter adds 0x9e3779b97f4a7c15 (the SplitMix64 step) first.
    u64 Mix64(u64 value);

    // Return the NUM/DEN nearest-rank percentile of the sorted samples SORTED: the sample at
    // one-based rank ceil(num*n/den), in integer arithmetic, so p50 of two samples is the
    // first and p100 the last.  A float rank truncates and sits one high, degenerating to
    // the maximum for n <= 100.  Return 0 for no sample.
    u64 Percentile(algo::aryptr<u64> sorted, i64 num, i64 den);

    // -------------------------------------------------------------------
    // cpp/lib/algo/line.cpp -- Line processing
    //

    // Accept data block DATA as input for the line buffer.  LinebufNext returns pointers
    // into DATA until it returns false, so DATA must stay valid until then.  IMPLIED_EOF
    // marks the last call: LinebufNext then returns a partial line (no \n) and sets EOF.
    void LinebufBegin(LineBuf &L, memptr data, bool implied_eof);

    // Scan the memory from LinebufBegin for the line separator '\n'.  On FALSE, a
    // remaining partial line is saved in LineBuf's BUF and recombined with incoming data,
    // copying only when needed.  Usage:
    // LinebufBegin(linebuf,data,true);
    // for (strptr line; LinebufNext(linebuf,line); ) {
    // <process line>
    // }
    bool LinebufNext(LineBuf &L, strptr &result);

    // Read up to newline (\n or \r\n) or end of file and return the substring without it.
    // memchr finds the newline, a word at a time.
    strptr GetLine(StringIter &S);

    // Return how many lines TEXT holds, as Line_curs counts them: a last line with no line end
    // is a line, and an empty TEXT holds none.
    int NLine(strptr text);

    // Line_curs holds the scanned string as a strptr to avoid copying a huge string; the
    // "strptr&" parameter prevents passing a temporary.  Newlines are handled as in
    // FileLine_curs.
    void Line_curs_Reset(Line_curs &curs, algo::strptr &text);
    void Line_curs_Reset(Line_curs &curs, algo::cstring &text);

    // Scan for next line.
    void Line_curs_Next(Line_curs &curs);
    void FileLine_curs_Reset(algo::FileLine_curs &curs, strptr filename);
    void FileLine_curs_Reset(algo::FileLine_curs &curs, algo::Fildes fd);
    void FileLine_curs_Next(algo::FileLine_curs &curs);

    // Wait until file FILENAME holds a line that starts with PREFIX, and return whether
    // it does.  The call blocks, reading the file every 100 ms for at most TIMEOUT.  A
    // missing file reads as empty, so the wait may start before the writer creates it.
    // A program uses it to wait for the line that a started server prints once it can
    // serve.  TIMEOUT bounds a failed start; start time depends on the host.
    bool WaitFileLine(strptr filename, strptr prefix, algo::UnDiff timeout);

    // Return the trimmed shell statement of TEXT that starts at the line beginning with
    // PREFIX: that line, the lines it continues with a trailing backslash or pipe, and
    // for a <<EOF here-document the lines up to EOF.  Empty when no line begins with
    // PREFIX.
    tempstr GetShellStatement(strptr text, strptr prefix);

    // Read LINE as a `key: value` line of front matter, the YAML block that opens a Markdoc
    // page or a skill file.  On success set NAME to the key and VALUE to the trimmed value
    // without the double or single quotes YAML writes around a string, and return true.
    // A key starts the line, holds no space, and is followed by a colon that ends the line
    // or precedes a space, so a URL such as http://host is no key.
    bool ReadFrontMatterFieldMaybe(strptr line, strptr &name, strptr &value);

    // Return the offset just past the front matter that opens the markdown TEXT, or 0 when
    // it opens with none.  Front matter is a block between two lines of three dashes at the
    // very top, holding at least one `key: value` line (ReadFrontMatterFieldMaybe), where every
    // other line is blank or continues the value above it, indented or dashed as YAML writes
    // a list.  Any other top line of dashes is a horizontal rule, and the text after it stays
    // text.  Every tool that reads front matter reads it through here alone.
    int GetFrontMatterEnd(strptr text);

    // Return the title of the markdown TEXT: the title key of its front matter, else the
    // text of its first heading after the front matter, else the empty string.  A Markdoc
    // page carries its title only in the front matter, and a plain markdown page only in
    // its heading.
    tempstr GetMarkdownTitle(strptr text);

    // -------------------------------------------------------------------
    // cpp/lib/algo/prlog.cpp -- prlog macro
    //

    // Write STR_IN, the text of one log call on LOGCAT stamped TSTAMP, to stdout or stderr
    // as LOGCAT says, whatever the filter.  A stream that EscapeTerm marked gets the line
    // through strptr_PrintTerm, so a terminal acts on none of its bytes.  A named (non-builtin) category prefixes each
    // line with its name, and show_tstamp prefixes the time.  It writes with WriteFile,
    // which loops to write all bytes, because some terminals push back and refuse the
    // data.
    // A failed write is not reported through the log, since the report would meet the
    // same failure.  The process ends with a nonzero exit code, because a tool whose
    // output was lost has not done its job.
    // A run of dots that algo::PrlogDot left open (FDb.dotline) is ended before any other
    // line, so no line lands after the dots; a replacement handler takes this on itself.
    void PrlogWrite(algo_lib::FLogcat *logcat, algo::SchedTime tstamp, strptr str_in);

    // Default prlog handler, called through algo_lib::_db.Prlog, which an application may
    // replace: write STR, logged on LOGCAT at TSTAMP, when LogcatFilterQ passes it.  The
    // filter runs once per call, so a throttled category counts each call once.
    void Prlog(algo_lib::FLogcat *logcat, algo::SchedTime tstamp, strptr str);

    // Write N progress dots to the stdout log and leave the line open.  Further dots
    // continue it.  Any other line logged through the default Prlog ends the run of dots
    // first.
    void PrlogDot(int n);

    // -------------------------------------------------------------------
    // cpp/lib/algo/retry.cpp -- retry_curs
    //

    // Turn the verbose log category back on if CURS turned it off.  A nested loop finds it
    // already off and leaves the restore to the outer loop.
    void retry_curs_Unmute(algo::retry_curs &curs);

    // Begin a retry loop with a WAIT_SEC budget in CURS; callers scale WAIT_SEC (for a
    // slow-build factor) and the cursor uses it as given.  FAILOK picks what exhaustion
    // means: by default the last comment is raised as the failure (the condition was
    // mandatory); with FAILOK the loop ends and logs the last comment once.
    void retry_curs_Reset(algo::retry_curs &curs, double wait_sec, bool failok = false);

    // Return true while the body of CURS has not accepted and the budget is unspent.  One
    // attempt always runs.  The comment is cleared before each attempt so the body just
    // appends.
    // The body runs with the verbose log category off, so a body polling a command five
    // times a second does not bury the comment under fifty identical command lines;
    // retry_curs_Next restores it.
    // When the loop ends, a verbose run logs the verdict: accept, proceed (budget spent
    // under failok) or giveup.  A failok loop logs its verdict and last comment even when
    // not verbose.  A loop without failok that spends its budget raises the last comment.
    bool retry_curs_ValidQ(algo::retry_curs &curs);

    // Turn verbose back on after the body of CURS, count the attempt, log its comment when
    // verbose, and sleep one poll interval before the next try (skipped once accepted).
    // A settling wait evaluates one condition five times a second, so the log carries a
    // line only when the comment differs from the previous one, with the time since the
    // loop began and a dot for each second between.
    void retry_curs_Next(algo::retry_curs &curs);

    // The cursor CURS is itself the handle the body reads and writes; return it.
    algo::retry_curs &retry_curs_Access(algo::retry_curs &curs);

    // -------------------------------------------------------------------
    // cpp/lib/algo/shell.cpp
    //

    // Append to STAGES the stage of each simple command that shell command line TEXT runs:
    // the command word, its quotes and escapes removed, and its arguments, as written, joined
    // by blanks, after the shell keywords, variable assignments and wrappers (sudo, env, exec,
    // nice, nohup, stdbuf, time, timeout, xargs, command) and their options that lead it, and
    // without its redirections.  The commands of a $( ), ` ` or <( ) substitution, wherever
    // it stands, inside ${ } and $(( )) too, come before the command around it, which holds
    // a word in its place; the commands of a line handed to a shell (bash -c, sh -c, eval,
    // watch, env -S) follow those of TEXT, and the commands of the substitutions in the body
    // of a heredoc with a bare delimiter follow those.  `X=1 timeout 600 amc -v 2>&1 | tail`
    // gives "amc -v" and "tail".  A caller takes the first word of a stage as the command it
    // runs.
    void GetShellStages(strptr text, algo::StringAry &stages);

    // -------------------------------------------------------------------
    // cpp/lib/algo/string.cpp -- cstring functions
    //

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
    strptr Pathcomp(strptr s, strptr expr);

    // Check whether Pathcomp expression PATHCOMP refers to the leftmost part of the key
    // (the third character of each step is 'L').
    bool LeftPathcompQ(algo::strptr pathcomp);

    // Append a NUL to RHS and return the C string.  The caller ensures there is no NUL in
    // the middle.  cstring is length-based and normally not null terminated, so pass it
    // through this to C library functions or the OS.
    char *Zeroterm(cstring &rhs);

    // Same for tempstr: some_unix_call(Zeroterm(tempstr(some_strptr)))
    char *Zeroterm(const tempstr &rhs);

    // Construct an ssim filename from a key: SsimFname("data", "abcd") -> data/abcd.ssim;
    // SsimFname("data/", "abcd.ef") -> data/abcd/ef.ssim
    tempstr SsimFname(strptr root, strptr rel);

    // Extract the namespace name from "ns.name"; same as Pathcomp(s,".LL").
    strptr GetNs(strptr s);

    // Return IDENT without its NS_NAME. prefix when it has one; an empty NS_NAME removes
    // any dotted prefix.  StripNs("abc", "abc.def") -> "def"; ("abc", "def.ghi") -> "def.ghi".
    strptr StripNs(strptr ns_name, strptr ident);

    // Echoes the MySQL function.  Treat STR as tokens separated by C and return tokens
    // 1..IDX; a negative IDX scans from the right.  Indexes are 1-based.
    // SubstringIndex("a.b.c", '.', 2) -> "a.b"; ('.', -2) -> "b.c"; ('.', 4) -> "a.b.c"
    strptr SubstringIndex(strptr str, char c, i64 idx);

    // Find the first occurrence of T in S at or after FROM and return its index, or -1
    // when T is absent or empty.  The case-sensitive search uses memchr on T's first
    // character to skip positions where T cannot begin, which are most of them in
    // ordinary text.
    i64 FindFrom(strptr s, strptr t, i64 from, bool case_sensitive);
    i64 FindFrom(strptr s, strptr t, i64 from);
    i64 FindFrom(strptr s, char c, i64 from);

    // Search left to right; return the index of the match, or -1.
    int FindChar(strptr lhs, char c);
    int FindStr(strptr lhs, strptr t, bool case_sensitive);
    int FindStr(strptr lhs, strptr t);
    int CompareNoCase(strptr lhs, strptr s);

    // Check strings for equality, optionally in a case-insensitive way
    bool StrEqual(strptr a, strptr b, bool case_sens);
    bool StartsWithQ(strptr s, strptr sstr, bool case_sensitive = true);
    bool EndsWithQ(strptr s, strptr sstr);

    // True if TEXT contains IDENT as a whole identifier, delimited by a non-identifier
    // character or the string edge.  A raw substring search would match w inside new().
    bool ContainsIdentQ(strptr text, strptr ident);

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
    int ReplaceIdent(cstring &str, strptr ident, strptr to);
    void MakeLower(strptr s);
    void MakeUpper(strptr s);

    // Align the columns of IN, split at SEP line by line: compute column widths, then
    // expand each column to its width with COLSPACE characters between.  FMT gives each
    // column's alignment as 'l', 'c' or 'r' (default 'l').
    // Tabulated("aa\tcc\tbb\nasdfasdf\t\tyy", "\t", "rl", 2) ->
    // aa  cc  bb
    // asdfasdf      yy
    tempstr Tabulated(strptr in, strptr sep, strptr fmt, int colspace);
    tempstr Tabulated(strptr in, strptr sep);

    // Decode into RESULT the character in the u32 STR of up to 4 characters (LSB first)
    // and return the number of characters read.  Supports \a, \b, \f, \n, \r, \t, \v, \',
    // \", \\, \?, octal (\OOO) and hex (\xHH).
    // LEN is the number of characters STR holds; with LEN 0 the call reads none
    // and returns 0, so a caller at the end of its input stops.
    int UnescapeC(u32 str, int len, u8 &result);
    int Replace(cstring &str, const strptr& from, const strptr& to, bool case_sensitive = true, bool preserve_case = true);

    // Replace in S each character found in FROM with the corresponding one in TO:
    // Translate("aabcd", "bd", "xy") -> "aaxcy"
    void Translate(strptr s, strptr from, strptr to);

    // Return the run of characters up to the next SEP or the end, and skip the SEP
    // characters that follow: sep="|", "a||b|" -> "a", rest "b|"; "|x" -> "", rest "x".
    strptr GetTokenChar(algo::StringIter &S, char sep);

    // Skip leading characters matching SEP and return the run up to the next SEP or EOF,
    // without skipping trailing separators.
    strptr GetWordCharf(algo::StringIter &iter, bool (*sep)(u32) = algo_lib::WhiteCharQ);

    // Skip leading whitespace in STR and return the next word.
    strptr GetTypeTag(strptr str);
    bool TryParseI32(algo::StringIter &iter, i32 &result);
    bool TryParseI64(algo::StringIter &iter, i64 &result);
    bool TryParseU32(algo::StringIter &iter, u32 &result);
    bool TryParseU64(algo::StringIter &iter, u64 &result);
    bool TryParseU128(algo::StringIter &iter, u128 &result);

    // Read a series of digits into RESULT and return success.
    bool TryParseDigits(algo::StringIter &S, double &result);

    // TODO: document these more carefully
    // Read digits N and return N / pow(10, length(N)); advance the index on success only.
    bool TryParseFraction(algo::StringIter &S, double &result);
    bool TryParseDouble(algo::StringIter &iter, double &result);

    // Set RESULT to the number TEXT holds whole: TryParseDouble reads it, leading white space
    // allowed, to its end.  Return false, RESULT unchanged, for an empty text, no number, or a
    // number followed by anything.  The whole-text forms of TryParse*, for a text that must be
    // one number: a field, an attribute, a version part.
    bool ParseWholeDoubleMaybe(strptr text, double &result);

    // Set RESULT to the u64 TEXT holds whole (TryParseU64 to its end, within the type); false,
    // RESULT unchanged, for any other text, a number past 2^64-1 included (ParseWholeDoubleMaybe).
    bool ParseWholeU64Maybe(strptr text, u64 &result);

    // Set RESULT to the i64 TEXT holds whole (TryParseI64 to its end, within the type); false,
    // RESULT unchanged, for any other text, a number past the type included.
    bool ParseWholeI64Maybe(strptr text, i64 &result);

    // Set RESULT to the i32 TEXT holds whole (TryParseI32 to its end, within the type); false,
    // RESULT unchanged, for any other text, a number past the type included.
    bool ParseWholeI32Maybe(strptr text, i32 &result);

    // Return the characters from the current position up to the next SEPARATOR, taken at
    // EOF if absent, and skip the SEPARATOR.
    strptr GetTokenStrptr(StringIter &iter, const strptr& separator);

    // If the next characters match STR, skip them and return true; CASE_SENS picks case
    // sensitive comparison.
    bool SkipStrptr(StringIter &iter, strptr str, bool case_sens);

    // Case-sensitive version
    bool SkipStrptr(StringIter &iter, strptr str);
    i64 ParseI64(StringIter &iter, i64 dflt);

    // Convert a string to a number; return DFLT on error or an empty string.  Junk at the
    // end is ignored; use the StringIter version to check for junk, or the -X version to
    // throw.
    u64 ParseU64(StringIter &iter, u64 dflt);
    int ParseI32(StringIter &iter, int dflt);
    u32 ParseU32(StringIter &iter, u32 dflt);

    // Find the first MATCH in S and return its range, or an empty range at the end of S.
    algo::i32_Range substr_FindFirst(const aryptr<char> &s, const aryptr<char> &match);

    // Search right to left; on failure return an empty range at the start of S.
    algo::i32_Range substr_FindLast(const aryptr<char> &s, const aryptr<char> &match);

    // Strip leading whitespace, return new strptr.
    strptr TrimmedLeft(strptr s);

    // Strip trailing whitespace, return new strptr.
    strptr TrimmedRight(strptr s);

    // TrimmedLeft + TrimmedRight
    strptr Trimmed(strptr s);

    // Scan STR for SEP, assumed beyond the right end if absent.  LEFT receives the
    // characters left of it and STR the characters right of it:
    // "abc.def", '.' -> left "abc", str "def"; "abc-def" -> left "abc-def", str "".
    void NextSep(algo::strptr &str, char sep, algo::strptr &left);
    void Word_curs_Reset(Word_curs &curs, strptr text);
    void Word_curs_Next(Word_curs &curs);

    // Skip leading whitespace, read the next word (GetWordCharf) and compare it to
    // TYPETAG, then skip whitespace after it.  Return true on a match; otherwise IN_STR
    // is unchanged.  " a  b " with tag "a" leaves "b ".
    bool StripTypeTag(strptr &in_str, strptr typetag);

    // Limit S to LEN characters, appending "..." when trimmed.
    tempstr LimitLengthEllipsis(strptr s, i64 len);
    algo::i32_Range ch_FindFirst(const algo::strptr &s, char match);
    algo::i32_Range ch_FindLast(const algo::strptr &s, char match);
    bool strptr_ReadStrptrMaybe(strptr , strptr );

    // Append / to STR unless it already ends in one: str << dirname << MaybeDirSep <<
    // filename.  The separator is always /; use ToWindowsPath for windows pathnames.
    void MaybeDirSep(cstring &str);
    void Attr_curs_Reset(Attr_curs &curs, strptr line);
    void Attr_curs_Next(Attr_curs &curs);

    // Compare two strings whose start address is 16-byte aligned.  Do not use this function.
    bool AlignedEqual(strptr a, strptr b);

    // Append TEXT to OUT line by line, re-indented, the first line at INDENT levels of four
    // spaces.  A line whose code ends with '{' (or '{' then only '}') indents the lines
    // after it; a line whose code starts with '}' and holds no other '}' outdents itself
    // and the lines after.  A // comment ends the line's brace scan and is copied as is;
    // /* */ comments are not understood.  Trailing whitespace is dropped and a line
    // beginning with # prints at column zero.
    void InsertIndent(algo::cstring &out, strptr text, int indent);

    // Convert a unix path to a windows path by replacing slashes with backslashes.
    tempstr ToWindowsPath(strptr path);

    // compatibility
    void reset(algo::cstring &lhs);
    void DayRange_curs_Reset(algo::DayRange_curs &curs, const algo::DayRange& range);
    void DayRange_curs_Next(algo::DayRange_curs &curs);
    bool DayRange_curs_ValidQ(algo::DayRange_curs &curs);
    algo::UnTime& DayRange_curs_Access(algo::DayRange_curs &curs);
    void u64_Ranges_curs_Reset(algo::u64_Ranges_curs &curs, strptr str);
    void u64_Ranges_curs_Next(algo::u64_Ranges_curs &curs);
    bool u64_Ranges_curs_ValidQ(algo::u64_Ranges_curs &curs);
    u64 &u64_Ranges_curs_Access(algo::u64_Ranges_curs &curs);
    void Append(algo::u64_RangesList &p, u64 item);
    strptr Yield(algo::u64_RangesList &p);
    void Sep_curs_Reset(algo::Sep_curs &curs, strptr line, char sep);
    void Sep_curs_Next(algo::Sep_curs &curs);

    // Set OUT to TEXT unless OUT holds text already, so the first of several reasons
    // stays: a parser records the error that explains the rest.
    void SetIfEmpty(algo::cstring &out, algo::strptr text);

    // -------------------------------------------------------------------
    // cpp/lib/algo/testrun.cpp -- Progress and separator lines a test runner prints
    //

    // Log the line a test runner prints before test INDEX of N (counting from 1), with the
    // time since START.  atf_x2 and atf_comp both print it.
    void PrlogTestProgress(i32 index, i32 n, algo::UnTime start);

    // Log the separator a test runner prints after each test: a rule, then a blank line.
    void PrlogTestSeparator();

    // -------------------------------------------------------------------
    // cpp/lib/algo/time.cpp -- UnTime / UnDiff functions
    //

    // Read an ISO 8601 zone designator at ITER and return whether one stood there: Z, or a
    // sign with hours and minutes, with or without a colon (+02:00, -0400, -07).  GMTOFF
    // receives the offset east of UTC in seconds (zero for Z) and ITER advances past it.
    // With no designator both stay as they were.
    bool ReadZoneOffset(algo::StringIter &iter, i64 &gmtoff);

    // Append to OUT the ISO 8601 offset of the local zone at instant T, such as -05:00.
    // UnTime and UnixTime print local time and then this offset, so the text names one
    // instant on every host, whatever its zone; ReadZoneOffset reads it back.
    void PrintLocalZone(algo::UnixTime t, algo::cstring &out);

    // Read the text at ITER by strftime-style format SPEC, fill the fields of OUT that SPEC
    // names, and return whether the text matched.  ITER advances past what was read.  A
    // format naming a field matches only by reading one (a digit or a month or weekday
    // name), because every numeric field reads zero with no digit under it, and a format
    // like %Y%m%d would match the empty string, which an absent json field, an unset ssim
    // attr and a blank column reduce to.  A format of literals alone matches by its literals.
    bool TimeStruct_Read(TimeStruct &out, algo::StringIter &iter, const strptr& spec);
    TimeStruct ToTimeStruct(UnDiff   U);
    TimeStruct ToTimeStruct(UnixDiff U);
    algo::UnixDiff ToUnixDiff(const TimeStruct &S);
    algo::UnDiff ToUnDiff(const TimeStruct &S);
    const algo::UnixTime LocalDate(UnixTime in);
    TimeStruct GetLocalTimeStruct(UnixTime U);
    TimeStruct GetLocalTimeStruct(UnTime U);
    const algo::UnTime LocalDate(UnTime in);
    algo::UnDiff StripDate(UnTime t);
    algo::TimeStruct GetGMTimeStruct(algo::UnTime U);

    // Return the instant that the local date and time of S name, or the zero time when S
    // names no date.  A repeated or skipped local time reads the same in every process
    // (GetLocalSecs).
    algo::UnixTime ToUnixTime(const TimeStruct &S);

    // Return the instant that the local date, time and nanoseconds of S name, or the zero
    // time when S names no date.  A repeated or skipped local time reads the same in every
    // process (GetLocalSecs).
    algo::UnTime ToUnTime(const TimeStruct &S);

    // empty string -> 0; invalid weekday -> -1; other weekdays map to 0..6, compatible with
    // struct tm's tm_wday
    int GetWeekday(strptr wday);
    const strptr GetWeekdayName(int index);
    int GetMonthZeroBased(strptr month);
    int GetWholeMonthZeroBased(strptr s);

    // Return the abbreviated month name (Jan, Feb, ...) for zero-based INDEX; empty when
    // out of range.
    const strptr GetMonthNameZeroBased(int index);
    const strptr GetMonthNameZeroBasedShort(int index);

    // DateCache -- Roughly 200x faster LocalDate
    const algo::UnTime DateCache_LocalDate(algo::DateCache &dc, UnTime in);
    algo::UnTime ToUnTime(WTime s);

    // Set OUT to the instant at NANOS nanoseconds into Julian day JULIAN, the form of an INT96
    // timestamp of Parquet (old Spark and Impala writers).  Return false, OUT unchanged, for
    // NANOS outside one day or a day past the roughly 292 years an i64 of ns spans.
    bool JulianToUnTime(i64 julian, i64 nanos, algo::UnTime &out);
    algo::UnTime ParseUnTime(StringIter &s, const algo::strptr spec);
    algo::UnTime ParseUnTime(const algo::strptr& s, const algo::strptr spec);

    // Set the TZ environment variable to ZONE and notify the C runtime.
    void SetTz(strptr zone);

    // -------------------------------------------------------------------
    // cpp/lib/algo/tstamp.cpp -- timestamp cache
    //

    // Allowing only for fixed length formats.
    void tstamp_cache_Init(TstampCache& cache, strptr spec, bool gmt);
    void tstamp_cache_Print(algo::TstampCache& cache, UnTime t, cstring& out);

    // -------------------------------------------------------------------
    // cpp/lib/algo/txttbl.cpp -- Ascii table
    //
    bool SaneTerminalQ();

    // -------------------------------------------------------------------
    // cpp/lib/algo/url.cpp
    //

    // Percent-decode IN (raw url, path); PLUS also translates '+' to space
    // (application/x-www-form-urlencoded).
    tempstr UrlDecode(strptr in, bool plus);

    // Parse HTTP URL IN into OUT: the path is the value of the first attr and the other
    // attrs are key-value pairs in order.
    void ParseUrl(algo::Tuple &out, strptr in);

    // Return IN percent-encoded: letters, digits and - _ . ~ stay, every other byte
    // becomes %XX.  A form value, a query name and a query value all take this encoding.
    tempstr UrlEncode(strptr in);

    // -------------------------------------------------------------------
    // cpp/lib/algo/uuid.cpp
    //
    void GenerateRandomUuid(algo::Uuid &uuid);
    algo::Uuid GenerateRandomUuid();
    bool NullUuidQ(const algo::Uuid &uuid);

    // -------------------------------------------------------------------
    // include/algo.inl.h -- Inline functions
    //

    // Refurbish: destroy and re-create object in place.
    // This function is exception-safe: if ~T throws an exception, T::T still gets
    // called.
    // Implementation note: explicit calls to destructor are checked for NULL pointer
    // by GCC, so the nonnull attribute is required.
    template<class T> inline void Refurbish(T &t) F_NONNULL;
    template<class T> inline i64 elems_N(const aryptr<T> &ary);
    template<class T> inline i64 ch_N(const aryptr<T> &ary);
    template<class T> inline void Fill(const aryptr<T> &lhs, const T &t);
    template<class T, class U> inline i64 Find(const algo::aryptr<T> &lhs, const U&t);
    template<class T> inline algo::aryptr<T> FirstN(const algo::aryptr<T> &lhs, u64 n);
    template<class T> inline algo::aryptr<T> LastN(const algo::aryptr<T> &lhs, u64 n);
    template<class T> inline algo::aryptr<T> RestFrom(const algo::aryptr<T> &lhs, u64 n);
    template<class T> inline algo::aryptr<T> qGetRegion(const algo::aryptr<T> &lhs, u64 lo, u64 n);
    template<class T> inline algo::aryptr<T> GetRegion(const algo::aryptr<T> &lhs, u64 lo, u64 n);
    template<class T> inline algo::aryptr<u8> BytesOf(const T &t);
    template<class T> inline T &qLast(const algo::aryptr<T> &ary);

    // Taylor series expansion. For x around 0.01, this produces 2 digits per
    // iteration, so with N=4 will be reasonably fast.
    inline double ExpTaylor(double x, int n);
    inline u32 ParseNum8(u64 x, u32 &ok);
    inline u32 ParseNum4(u32 x, u32 &ok);
    inline u32 aParseNum8(strptr s, u32 &ok);
    inline u32 aParseNum4(strptr s, u32 &ok);
    inline int ParseOct1(u32 c, u8 &result);

    // C           single hex character, upper or lowercase
    // RETURN      value of hex character
    // RESULT      value of hex digit
    // RETURN      success code
    inline int ParseHex1(u32 c, u8 &result);
    //     (user-implemented function, prototype is in amc-generated header)
    // inline u32 strptr_Hash(u32 prev, algo::strptr val);
    inline u32 cstring_Hash(u32 prev, const algo::strptr &val);

    // Use hardware CRC32C intrinsics on x86 builds with SSE4.2 and on ARM builds whose
    // target carries the CRC32 instructions, which -mcpu=neoverse-n1 and Apple Silicon
    // both do.  Otherwise, forward to CRC32StepSw in crc32.cpp, the same CRC-32C from a table.
    inline u32 CRC32Step(u32 old, const u8 *x, size_t len);
    inline int P1Mod(int a, int b);
    inline u32 u32_Count1s(u32 x);
    inline u32 u8_Count1s(u8 x);
    inline u32 u16_Count1s(u16 x);
    inline u32 u64_Count1s(u64 x);
    inline u32 u128_Count1s(u128 x);
    template<class T> inline void ZeroBytes(T &t);
    template<class T, class U> inline T PtrAdd(U *ptr, int_ptr offset);
    template<class T> inline void TSwap(T &a, T &b);

    // Default, and invalid, value for Fildes is -1. 0 is a valid value (stdin)!
    inline bool ValidQ(Fildes fd);
    inline int i32_NegateIf(int x, bool i);
    inline i64 i64_NegateIf(i64 x, bool i);
    inline float float_NegateIf(float x, bool i);
    inline double double_NegateIf(double x, bool i);
    inline double DRound(double a);
    inline double DCeiling(double a);
    inline double DFloor(double a);
    inline double DTrunc(double a);

    // Clipping to an open interval (exclisive upper limit) [0..hi-1] or [lo..hi-1]
    inline int Clipped(int a, int hi);
    inline int Clipped(int a, int lo, int hi);

    // Clipping to a closed interval lo..hi
    inline double Clippedf(double a, double lo, double hi);

    // unsigned subtract with clipping
    inline u64 u64_SubClip( u64 a, u64 b);
    inline u32 u32_SubClip( u32 a, u32 b);
    inline u16 u16_SubClip( u16 a, u16 b);
    inline int Abs(i8  a);
    inline int Abs(i16 a);
    inline i32 Abs(i32 a);
    inline i64 Abs(i64 a);
    inline f32 Abs(f32 a);
    inline f64 Abs(f64 a);
    inline f80 Abs(f80 a);

    // Read big-endian word
    inline u16 ReadBE16(const void *val);
    inline u32 ReadBE32(const void *val);
    inline u64 ReadBE64(const void *val);

    // Read little-endian word
    inline u16 ReadLE16(const void *val);
    inline u32 ReadLE32(const void *val);
    inline u64 ReadLE64(const void *val);

    // Forward:  returns 0-based index of least significant bit that is set
    // Reverse:  returns 0-based index of most  significant bit that is set.
    // input argument must not be zero.
    // input result in 0 is undefined.
    inline u32 u32_BitScanForward(u32 v);
    inline u64 u64_BitScanForward(u64 v);
    inline u32 u32_BitScanReverse(u32 v);
    inline u64 u64_BitScanReverse(u64 v);
    inline u32 u16_BitScanForward(u16 v);
    inline u32 u16_BitScanReverse(u16 v);
    inline u32 u8_BitScanForward(u8 v);
    inline u32 u8_BitScanReverse(u8 v);
    inline u64 u128_BitScanForward(u128 v);
    inline u64 u128_BitScanReverse(u128 v);
    inline u32  CeilingLog2(u32 orig);
    inline u64  CeilingLog2(u64 orig);

    // Return the bytes EncodeVLCLEU64 writes for V, 1 to 10: one per 7 bits up to the top set
    // bit, and 1 for zero.
    inline int VLCLEU64Bytes(u64 v);
    inline u32  FloorLog2(u32 i);
    inline u64  FloorLog2(u64 i);
    inline u32 BumpToPow2(u32 i);
    inline u64 BumpToPow2(u64 i);
    inline u64   u64_CeilPow2(u64 a, u64 b);
    inline u32   u32_CeilPow2(u32 a, u32 b);
    inline u64    u64_ModPow2(u64 a, u64 b);
    inline u32    u32_ModPow2(u32 a, u32 b);
    inline bool     u64_Pow2Q(u64 i);
    inline bool     u32_Pow2Q(u32 i);

    // get CPU HZ value as u64
    inline u64 get_cpu_hz_int();

    // get CPU HZ value as double
    inline double get_cpu_hz();

    // cpu_hz (untyped SchedTime)
    // use this for timestamps.
    // these calls may be pipelined and reordered, so measuring instruction
    // latency with these is not possible. for that, use rdtscp
    // On Linux ARM the counter is the generic timer's virtual count, cntvct_el0,
    // which every core reads at the one fixed rate cntfrq_el0 states.
    inline u64 get_cycles();

    // Convert scheduler time units to seconds.
    inline double ToSecs(SchedTime ticks);
    inline algo::UnDiff ToUnDiff(SchedTime ticks);
    inline algo::SchedTime ToSchedTime(double secs);
    inline algo::UnTime ToUnTime(UnixTime t);
    inline algo::UnixTime ToUnixTime(UnTime t);
    inline double ToSecs(UnDiff t);
    inline double ToSecs(UnTime t);
    inline algo::UnixTime CurrUnixTime();

    // use this for performance measurements.
    // according to Intel software manual, lfence followed by rdtsc
    // is the beez knees.
    inline u64 rdtscp();
    inline algo::UnixDiff UnixDiffHMS(i64 h, int m, int s);
    inline algo::UnDiff UnDiffSecs(double d);
    inline algo::UnDiff UnDiffMsecs(const i64 i);
    inline algo::UnDiff UnDiffUsecs(const double d);
    inline algo::UnTime UnTimeSecs(double d);
    inline algo::UnDiff UnDiffSecs(i64 i);
    inline algo::UnDiff UnDiffSecs(i32 i);
    inline algo::UnDiff UnDiffHMS(int h, int m, int s);

    // Current value of get_cycles();
    inline algo::SchedTime CurrSchedTime();

    // Elapsed time in seconds between two SchedTimes.
    inline double ElapsedSecs(algo::SchedTime start, algo::SchedTime end);
    inline algo::WDiff ToWDiff(algo::UnixDiff d);
    inline algo::WDiff ToWDiff(algo::UnDiff d);
    inline algo::UnixDiff ToUnixDiff(algo::WDiff d);
    inline algo::WTime ToWTime(algo::UnTime s);
    inline algo::UnDiff ToUnDiff(algo::WDiff d);
    inline algo::UnixTime ToUnixTime(algo::WTime nt);
    inline algo::WTime ToWTime(algo::UnixTime t);
    inline double ToSecs(algo::WDiff t);

    // Append and end-of-line sequence to string S.
    inline void eol(cstring &s);
    inline algo::strptr ToStrPtr(memptr buf);

    // Note: cstring << algo::ToLower(int) will output an *integer*, not a character
    inline int ToLower(int i);

    // Note: cstring << algo::ToUpper(int) will output an *integer*, not a character
    inline int ToUpper(int i);
    inline char ToLower(char i);
    inline char ToUpper(char i);
    inline algo::i32_Range TFind(const strptr &s, char match);
    inline algo::i32_Range TRevFind(const strptr &s, char match);
    inline algo::aryptr<char> ch_FirstN(const strptr &lhs, u64 n);
    inline algo::aryptr<char> ch_LastN(const strptr &lhs, u64 n);
    inline algo::aryptr<char> ch_RestFrom(const strptr &lhs, u64 n);
    inline algo::aryptr<char> ch_GetRegion(const strptr &lhs, u64 lo, u64 n);
    inline i64 ch_N(const strptr &s);
    inline int ch_First(const strptr &s, int dflt = 0);
    inline int ch_Last(const strptr &s, int dflt = 0);
    inline i64 ch_N(const tempstr &str);
    inline int range_N(const i32_Range &rhs);
    inline algo::aryptr<u8> strptr_ToMemptr(algo::aryptr<char> rhs);
    inline algo::aryptr<char> memptr_ToStrptr(algo::aryptr<u8> rhs);

    // if next character matches WHAT, skip and return true
    // otherwise return false
    inline bool SkipChar(StringIter &iter, char what);

    // Convert string to numeric type.
    // If there is an error, or string is empty, return DFLT.
    // If there is junk at the end of the string, silently ignore it.
    // Use StringIter version to check for junk, or use -X version to throw exception.
    inline int ParseI32(strptr str, int dflt);
    inline u32 ParseU32(strptr str, u32 dflt);
    inline i64 ParseI64(strptr str, i64 dflt);
    inline u64 ParseU64(strptr str, u64 dflt);
    inline algo::Attr_curs &Attr_curs_Access(Attr_curs &curs);
    inline bool Attr_curs_ValidQ(Attr_curs &curs);
    inline bool Line_curs_ValidQ(Line_curs &curs);
    inline strptr &Line_curs_Access(Line_curs &curs);
    inline bool Word_curs_ValidQ(Word_curs &curs);
    inline strptr &Word_curs_Access(Word_curs &curs);
    template<class T> inline void Init_Set(StringDesc &desc, void(*fcn)(T&));
    template<class T> inline void SetnumMaybe_Set(StringDesc &desc, bool(*fcn)(T&, i64 num));
    template<class T> inline void Geti64_Set(StringDesc &desc, i64(*fcn)(T&, bool &));
    template<class T> inline void Getary_Set(StringDesc &desc, algo::aryptr<char>(*fcn)(T&));
    inline strptr &FileLine_curs_Access(algo::FileLine_curs &curs);
    inline bool FileLine_curs_ValidQ(algo::FileLine_curs &curs);
    inline bool Sep_curs_ValidQ(algo::Sep_curs &curs);
    inline strptr &Sep_curs_Access(algo::Sep_curs &curs);
    inline u32 u16_FmtBuf(u32 value, u8 *buf);
    inline algo::cstring &operator<<(algo::cstring &out, const char* t);
    inline algo::cstring &operator<<(algo::cstring &out, const ListSep &t);
    inline algo::cstring &operator<<(algo::cstring &out, const strptr &t);

    // Print T, a long long, as the i64 it equals.  i64 is a long, and where int64_t is a
    // long long -- macOS -- a library's int64_t has no exact match among the overloads.
    inline algo::cstring &operator<<(algo::cstring &out, long long t);

    // Print T, an unsigned long long, as the u64 it equals.
    inline algo::cstring &operator<<(algo::cstring &out, unsigned long long t);
    inline algo::cstring &operator<<(algo::cstring &out, void (*t)(algo::cstring &));

    // SameSign returns false if one of the arguments is zero.
    template<typename T> inline bool SameSignQ(T a, T b);

    // Compare two strings for equality, case-sensitively
    //     (user-implemented function, prototype is in amc-generated header)
    // inline bool strptr_Eq(algo::strptr a, algo::strptr b);

    // Test if string A is lexicographically less than string B.
    // inline bool strptr_Lt(algo::strptr a, algo::strptr b);

    // reverse bit order in a byte
    inline u8 u8_ReverseBits(u8 b);

    // Return unix-epoch time with nanosecond resolution
    // On Linux, this function calls clock_gettime() which takes about
    // 30ns and uses rdtsc() to increase underlying clock resolution
    inline algo::UnTime CurrUnTime();
    //     (user-implemented function, prototype is in amc-generated header)
    // inline i32 strptr_Cmp(algo::strptr a, algo::strptr b);

    // helper: N bytes as chars
    template<typename T> inline bool DecodeNChars(algo::memptr &buf, i64 n, T &result);

    // Reverse all 64 bits of a u64
    inline u64 BitReverse64(u64 x);
}

// -----------------------------------------------------------------------------

// Keyval printing support. Usage:
// tempstr() << Keyval("a", something printable).
// - insert double space if necessary
// - if key is empty, only value is printed (i.e. anomymous arg)
// - both key and value are ssim-quoted (i.e. c++ quoting rules but outer quotes can be single or double)
// - reasonably fast.
template<class Val> struct Keyval_ {
    const algo::strptr &key;
    Val &val;
    Keyval_(const algo::strptr &a, const Val &b) :key(a),val((Val&)b) {
    }
    Keyval_(const Keyval_ &rhs) : key(rhs.key), val((Val&)rhs.val) {
    }
private:
    void operator =(const Keyval_ &) {
    }
};

template<class Val> inline algo::cstring &operator <<(algo::cstring &lhs, const Keyval_<Val> &kv) {
    int start=algo::BeginKeyval(lhs,kv.key);
    lhs<<kv.val;
    return algo::EndKeyval(lhs,start);
}

template<class Val> Keyval_<Val> inline Keyval(const algo::strptr &key, const Val &val) {
    return Keyval_<Val>(key,val);
}

// -----------------------------------------------------------------------------

namespace algo_lib { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib/algo/backtrace.cpp -- Print stack trace in case of crash
    //

    // Return the GNU build id of the ELF file at PATH, in hex: the NT_GNU_BUILD_ID note of a note
    // section, which strip keeps; empty where none is read (no such file, no ELF64 file, no note,
    // or a host without ELF).
    tempstr GetBuildId(algo::strptr path);

    // -------------------------------------------------------------------
    // cpp/lib/algo/bin_decode.cpp
    //

    // Begin one decode of a generated wire codec (PbufDecode, JsonDecode, ThriftDecode, a
    // skip of a nested Thrift value): enter one nesting level, and at the outermost level
    // reset the allocation count (WireDecodeAlloc).  Return false past 100 levels, the limit
    // of protobuf: a recursive message (a value holding a list of values) is otherwise as deep
    // as its input, and a hostile input of 2 bytes per level overflows the stack.  Every call
    // is paired with WireDecodeEnd.
    bool WireDecodeBegin();

    // End the decode that WireDecodeBegin began.
    void WireDecodeEnd();

    // Count N bytes of array capacity the decode reserved for a repeated element (0 when the
    // array had room); return false once the outermost decode has reserved past
    // wire_alloc_max.  An empty submessage takes 2 bytes of input and a record of 100 or more,
    // so a decode is bounded by what it allocates.
    bool WireDecodeAlloc(i64 n);

    // -------------------------------------------------------------------
    // cpp/lib/algo/cpu_hz.cpp -- Obtain cpu_hz from a source that states it, never by measuring
    //

    // Whether CPUINFO declares the counter fixed-rate (the constant_tsc flag).  A guest often makes
    // no claim, so absence of the flag is not proof; a cpuinfo with no flags line passes.
    bool ConstantTscQ(strptr cpuinfo);

    // The TSC rate in kHz that the kernel log LOG states, 0 when no line states it.  The kernel
    // logs "tsc: Detected <MHz> MHz processor" early in a boot and, where it refines the figure
    // against another clock, "tsc: Refined TSC clocksource calibration: <MHz> MHz" later; the
    // last such line is the rate the kernel keeps (its tsc_khz).  LOG is /dev/kmsg's records
    // or dmesg's lines: a line matches wherever its "tsc: " stands.
    u64 TscKhzFromKernelLog(strptr log);

    // Return the counter's rate in Hz as the machine states it, or 0 when it states none: the
    // kernel's calibrated tsc_freq_khz on x86, cntfrq_el0 on Linux ARM, the Mach timebase on macOS.
    // The rate is read, never measured.
    double GetCpuHzKernel();

    // Install HZ as the process's cycles<->seconds calibration, or refuse an implausible value.
    // REJECTED names the figures of the sources tried before HZ, which the refusal prints with
    // the range it applied.
    void ApplyCpuHz(double hz, algo::strptr rejected = "");

    // Pick the counter's rate in Hz from the figures each source gives (0 when it gives none), in
    // order of trust: the kernel's export KERNEL_HZ, the variable ENV_HZ, the host file HOST_HZ,
    // then the P-state figures, cpufreq's ceiling SYSDEV_HZ and cpuinfo's current clock CPUINFO_HZ.
    // A P-state figure describes the core's clock, not the counter's, so it serves only a machine
    // that states no rate.  A figure outside the range a process schedules on is passed over and
    // appended to REJECTED as <source>:<hz>.  SOURCE receives the name of the source taken; with none
    // in range, the result is CPUINFO_HZ, which ApplyCpuHz refuses.
    double SelectCpuHz(double kernel_hz, double env_hz, double host_hz, double sysdev_hz, double cpuinfo_hz, algo::cstring &source, algo::cstring &rejected);
    void InitCpuHz();

    // Demand a stated rate of the cycle counter, for a process that schedules on the counter and
    // whose numbers a wrong rate would falsify (a scheduler, a load generator), or exit.  The sources
    // and their order are SelectCpuHz's: the kernel export, the variable TSCFREQ_ENV, the host file
    // TSCFREQ_PATH, never a P-state figure and never a measurement, since a startup measurement
    // mis-scales every conversion.  The counter must also tick at a fixed rate: the constant_tsc flag
    // or a stated rate vouches.  A stated rate other than the one InitCpuHz took (the kernel's
    // export or a P-state figure) replaces it.
    void RequireKernelCpuHz(strptr tscfreq_path, strptr tscfreq_env);

    // -------------------------------------------------------------------
    // cpp/lib/algo/crc32.cpp -- Software-based CRC32
    //

    // This is a low-quality random number generator suitable for simple tasks...
    // Set seed for srng state
    void srng_SetSeed(algo_lib::Srng &srng, int z, int w);

    // retrieve random u32
    u32 srng_GetU32(algo_lib::Srng &srng);

    // retrieve random double in 0..1 range
    double srng_GetDouble(algo_lib::Srng &srng);

    // -------------------------------------------------------------------
    // cpp/lib/algo/errtext.cpp
    //

    // Reset value of algo_lib::_db.errtext and return it for further editing
    // Usage:
    // algo_lib::ResetBadTags() << ...errors...
    algo::cstring &ResetErrtext();

    // Add key-value pair to algo_lib::_db.errtext
    // Error text beyond a reasonable limit is discarded -- keep errors short!
    void AppendErrtext(const strptr &name, const strptr &value);

    // Retrieve whatever bad tags were saved with AppendErrtext, and clear the state.
    // String read functions call AppendErrtext to report what they could not read.
    tempstr DetachBadTags();

    // Increment algo_lib::_db.trace.tot_insert_err
    // And print accumulated 'bad tags' using prerr.
    // if SetShowInsertErrLim was previously called.
    void NoteInsertErr(strptr tuple);

    // -------------------------------------------------------------------
    // cpp/lib/algo/file.cpp -- File functions
    //

    // User-defined cleanup trigger fildes field of ctype:algo_lib.FLockfile
    // With KEEP set, the file survives: the flock alone was the lock, and its content stays as a
    // record.  The mtime is refreshed on release, so a reader can judge how long ago the holder let go.
    //     (user-implemented function, prototype is in amc-generated header)
    // void fildes_Cleanup(algo_lib::FLockfile &lockfile); // dmmeta.ffunc:algo_lib.FTempfile.fildes.Cleanup

    // If PATH is an existing path, leave it unchanged
    // On Windows, If PATH.EXE is an existing path, return that
    // Return true if file exists
    bool TryExeSuffix(algo::cstring &path);

    // Return the first file named FNAME in a directory of the PATH, in PATH order, or an
    // empty string when no directory holds one.  A relative PATH entry yields a relative
    // path, and the current directory is searched only where the PATH names it, as a
    // shell's lookup of a command name does.  Use it to ask whether a program is installed.
    tempstr PathSearch(strptr fname);

    // Update FNAME to be a filename that can be passed to Unix exec call.
    // An absolute FNAME is kept; a relative one names a file of the current directory when
    // one exists, else the first file PathSearch finds, else it is kept.
    void ResolveExecFname(algo::cstring &fname);

    // Close every descriptor above stderr but KEEP, leaving an exec'd program its
    // three standard streams and nothing else.  Call this in the child, after the
    // fork and before the exec.  A KEEP of -1 keeps none; a child keeps the pipe it
    // reports a failed exec through, which closes at the exec itself.
    //
    // A command that inherits a descriptor holds what the descriptor holds for as
    // long as it runs, without knowing it: a listening socket keeps its port
    // bound, an unlinked file keeps its blocks, a lock keeps its holder alive.  A
    // gateway's port outliving the gateway and reappearing as "address already in
    // use" under an unrelated process name is this leak read from the far end.
    // The child inherits whatever the parent had open, so the close belongs in one
    // place rather than at each parent that happens to hold something.
    //
    // close_range does it in one syscall and skips no descriptor; walking the
    // table one close at a time stops at the first hole unless it is bounded by
    // the limit instead, which is what a kernel without the syscall gets.
    void CloseInheritedFd(int keep = -1);

    // Raise this process's soft limit on open descriptors to its hard limit, and return the soft
    // limit in force.  Call it once at start from a process that holds a descriptor per resource.
    // Darwin stops at OPEN_MAX.
    u64 RaiseFdLimit();

    // -------------------------------------------------------------------
    // cpp/lib/algo/fmt.cpp -- Print to string / Read from string
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void ErrorX_Print(algo_lib::ErrorX &row, algo::cstring &str); // dmmeta.cfmt:algo_lib.ErrorX.String

    // -------------------------------------------------------------------
    // cpp/lib/algo/iohook.cpp
    //

    // Watch PARENT on this process's queue so the wait loop sends this process SIGKILL
    // when PARENT exits, as PR_SET_PDEATHSIG does on Linux.  Return false when the
    // queue refuses: PARENT is gone, or this is a forked child whose parent's kqueue
    // did not survive.  Only macOS watches.
    bool DieWithWatchQ(i32 parent);

    // Open this process's event queue, which every iohook registers with and the main
    // loop waits on, and pick how the loop waits on it.
    // The queue closes at exec: a started program that held it could add a descriptor
    // with a pointer of its choosing, which this process would follow as an iohook.
    // On Linux the loop waits to the nanosecond with epoll_pwait2 when one probe call
    // succeeds (kernel 5.11+).  epoll_wait rounds a wait down to whole milliseconds, so
    // a process with a 10ms timer spins a tenth of a core on zero timeouts.  A preloaded
    // netstack (vma, xlio) takes over epoll_wait and leaves epoll_pwait2 to libc.  A
    // process that waited with epoll_pwait2 there would read the kernel's epoll set, where
    // the netstack registered descriptors with its own data, follow that data as an
    // iohook and crash.  So every process, a client tool as much as a cluster process,
    // waits with epoll_wait when the two names resolve to different objects.
    void IohookInit();

    // True when the dynamic linker resolves SYM1 and SYM2 to functions of one loaded
    // object, such as libc.  False when either name resolves to nothing, or when the two
    // resolve to different objects: a preloaded library took over one name and left the
    // other to the object that defines both.  Only Linux resolves names; elsewhere false.
    bool SameObjectQ(strptr sym1, strptr sym2);

    // Register IOHOOK to be called when IO is possible, edge triggered, for INFLAGS.
    // Re-registering replaces the flag set.  A descriptor carries one registration, so
    // two hooks may not claim the same fd.  A socket or pipe must be in non-blocking
    // mode (algo::SetBlockingMode), or the process stops with algo_lib.iohook_blocking.
    void IohookAdd(algo_lib::FIohook& iohook, algo::IOEvtFlags inflags) __attribute__((nothrow));

    // De-register interest in iohook
    void IohookRemove(algo_lib::FIohook& iohook) __attribute__((nothrow));

    // Deliver the i/o events the platform's queue holds now, without waiting, and
    // return how many it delivered.  A process whose waiting an outer event loop owns
    // overrides the giveup_time step with a step of its own (an Alias field and an
    // fstep on it, rule cpp.hook) that polls here and reports when the loop next has
    // work; the count tells it whether to run another pass at once.
    int IohookPoll();

    // Give up unused time to the OS: compute the clocks to sleep before the next
    // scheduling cycle, up to algo_lib::_db.limit.  The sleep is zero when the previous
    // cycle did not sleep, which prevents deadlock when a step creates work for an
    // earlier step in the main loop.
    //     (user-implemented function, prototype is in amc-generated header)
    // void giveup_time_Step(); // dmmeta.fstep:algo_lib.FDb.giveup_time

    // -------------------------------------------------------------------
    // cpp/lib/algo/lib.cpp -- Main file
    //

    // Keep in FAIL the failure of command CMD, which ended with wait status STATUS, unless
    // STATUS is 0 or FAIL holds an earlier failure.  FAIL holds two keyvals, cmd and status
    // (DescribeWaitStatus), and no record head, so the caller's record carries them after
    // its own head and before its own comment.  A caller that runs one command per pattern
    // of a selection runs every pattern, then fails with FAIL, so a failure on one
    // pattern's rows holds back no other pattern.
    void KeepFirstFail(algo::cstring &fail, algo::strptr cmd, int status);

    // Record child wait status STATUS as this process's exit facts: exit_code gets the
    // shell-convention code (exit N -> N, signal -> 128+signal) and exit_signal gets
    // the terminating signal, or 0.  The one site that decomposes a wait status.
    void ExportWaitStatus(int status);

    // Set exit time of main loop to current time.  A fixed-task tool calls this as its
    // normal end.  A server ends on its own instead: MainLoop returns once no FIohook,
    // non-empty step list or timehook keeps the next cycle below infinity, and a server that
    // calls this hides whichever of them a state bug left alive.  It drains inbound shm
    // (c_shmhdr->eof, or cd_poll_read_Remove at the peer's end of stream), leaves signaled
    // mode (lib_ams::SetSignaledMode(false)) before MainLoop ends, since lib_ams::Uninit runs
    // after it, calls fdin_RemoveAll at stdin EOF, removes the reaping timehook
    // once waitpid answers ECHILD, and removes an FCmd at its in-fbuf EOF.
    void ReqExitMainLoop();
    //     (user-implemented function, prototype is in amc-generated header)
    // void fd_Cleanup(algo_lib::FFildes &fildes); // dmmeta.ffunc:algo_lib.FFildes.fd.Cleanup
    // void fildes_Cleanup(algo_lib::FIohook &iohook); // dmmeta.ffunc:algo_lib.FTempfile.fildes.Cleanup

    // Fire the due time hook at the top of the work-band heap: reschedule it DELAY
    // clocks out if recurrent, else remove it from the heap, then call it.
    // void bh_timehook_Step(); // dmmeta.fstep:algo_lib.FDb.bh_timehook

    // Call the armed steps of the work band.
    // void step_armed_Step(); // dmmeta.fstep:algo_lib.FDb.step_armed

    // Call the armed steps of the idle band.
    // void step_armed_idle_Step(); // dmmeta.fstep:algo_lib.FDb.step_armed_idle

    // Fire the due time hook at the top of the idle-band heap, as bh_timehook_Step does
    // for the work band.  Steps() calls it after the output band, so an idle hook never
    // delays a pass's flush.
    // void bh_timehook_idle_Step(); // dmmeta.fstep:algo_lib.FDb.bh_timehook_idle

    // Check signature on incoming data
    // bool dispsigcheck_InputMaybe(dmmeta::Dispsigcheck &dispsigcheck); // dmmeta.ffunc:algo_lib.FDb.dispsigcheck.InputMaybe

    // Return the signature digest of dispatch DISPSIG as compiled into this binary, or
    // zero when the binary has no such dispatch.  The 40-character hex form is
    // `tempstr() << GetDispsig(...)`.
    algo::Signature GetDispsig(algo::strptr dispsig);

    // Apply the common options that the tool's generated reader put in
    // algo_lib::_db.cmdline, and return true when the tool should load its input and
    // run.  HELP is the usage text; ERR holds the reader's errors.  -debug, -verbose
    // and -trace always take effect.  -version prints the source revision; -signature
    // prints the compiled dispatch signatures; -help overrides both.  Then ERR prints,
    // then -help prints HELP.  ERR and -help set the exit code to 1.  After any of
    // these four the function returns false.
    //     (user-implemented function, prototype is in amc-generated header)
    // bool cmdline_OnArgv(const char *help, algo::strptr err); // dmmeta.ffunc:algo_lib.FDb.cmdline.OnArgv

    // Give a forked child a clean signal state, in the child between fork and exec:
    // every signal takes its default disposition, but signal N with bit N set in
    // SIGIGN, which is ignored, and then the signal mask is empty.  The dispositions
    // are all in place before the mask empties, so a signal that arrived since the
    // fork is delivered to the disposition the child asked for.
    //
    // A child inherits its parent's handlers until exec, its ignored signals across
    // exec, and its signal mask across exec.  A kill aimed at the child before exec
    // would run the parent's handler and be consumed.  A stop signal the parent
    // blocked -- SIGHUP under a shell that blocks it -- would stay pending in the
    // command for its whole life, and the supervisor would wait out its grace and
    // kill it.  So nothing a child does may rest on what its parent blocked or
    // ignored.  Each process sets up the signals it uses for itself.  A process that
    // writes to a socket or a pipe whose reader may vanish ignores SIGPIPE, as
    // SetupExitSignals does, and SetupHangupSignal unblocks SIGHUP.
    void ResetChildSignal(u64 sigign = 0);

    // Fork a child that is to exec.  Return its pid in the parent, 0 in the child, -1 on
    // failure.  The child returns with a clean signal state (ResetChildSignal), the
    // parent with its old mask.
    // Every signal stays blocked from before the fork until the child has reset its
    // handlers, because a child is the parent's image until then: a supervisor's SIGTERM
    // to the child's group would run the supervisor's handler in the child, write the
    // stop byte into the shared stop pipe, and shut the supervisor down.  A signal that
    // arrives meanwhile waits, and the reset delivers it to the default action.
    int ForkChild();

    // Block SIGPIPE in this process, so a write to a gone reader answers EPIPE.  A
    // daemon, and a tool whose run outlives a peer it writes to (a gateway socket, a
    // child's stdin pipe), calls this first in Main, before starting a thread, because a
    // thread takes its mask from its creator; a library and any other tool keep the default.  Never
    // unblock SIGPIPE afterward or wait with a mask that leaves it unblocked: the
    // pending signal would be delivered and end the process.  A child starts with an
    // empty mask (ResetChildSignal).
    void BlockSigpipe();

    // Return this process's pid as the host sees it; every pid a process publishes is
    // this one.  In a pid namespace getpid differs while /proc stays the host's, so
    // /proc/self resolves to the host pid.  Off Linux, or with no /proc, it is getpid.
    int GetHostPid();

    // Return true when no process with host pid PID exists.  Use the host's /proc,
    // because kill(PID, 0) inside a pid namespace misses host pids.  Only a missing
    // entry proves absence; any other failure, such as a permission refusal, names a
    // live process.  Off Linux, kill with ESRCH alone proves absence.
    bool HostPidGoneQ(int pid);

    // Return the pid that this process's pid namespace gives the process with host pid
    // HOST_PID, or 0 when it is gone or in a namespace above this one.  A published pid
    // is a host pid (GetHostPid), and a process inside a pid namespace, such as a
    // supervisor in a container, signals it only by this pid.  A target in a sibling
    // namespace answers that namespace's pid, which no caller meets, since each one
    // addresses a process of its own host.  Off Linux, or with no NSpid, return HOST_PID while
    // it lives.
    // Test the answer before a kill: kill(0, sig) signals the caller's own process group.
    int GetLocalPid(int host_pid);

    // Return the host pid of this process's child PID, given by its own namespace's
    // pid, or 0 when not found.  An exited child keeps its entry until reaped, so call
    // before the reap.  Off Linux, or in the host's namespace, return PID.
    int GetChildHostPid(int pid);

    // Reap one exited child without blocking.  Return its pid, 0 when none has exited,
    // or -1 with errno set (ECHILD for no child).  STATUS receives its wait status and
    // HOST_PID its host pid, which names its death record.
    int ReapChild(int &status, int &host_pid);

    // Arrange for this process to get SIGKILL when its parent exits.  Call it in a child
    // between fork and exec, or in a running process.  Linux uses PR_SET_PDEATHSIG,
    // which survives exec and clears in a forked child.  On macOS a running algo_lib
    // process watches its parent on its own queue, and a child between fork and exec
    // passes its pid and its parent's through ALGO_DIE_WITH for IohookInit to watch from
    // startup.  So there the guarantee holds only for algo_lib programs whose loop reads
    // the queue; another program, or one in a blocking call, outlives its parent.
    // Without it a cluster's processes outlive a killed supervisor and spin.
    void DieWithParent();

    // Return the name of the temp directory, defaulting to temp/<procname> from argv[0],
    // and create the directory as needed.
    algo::strptr GetTempDir();

    // Create a temp file under _db.tempdir and point tempfile.fildes at it.  PREFIX is a
    // namespace-unique name such as "amc.xyz", which makes "temp/amc/xyz.XXXXXX".  The
    // computed filename is saved to tempfile.filename.
    void TempfileInitX(algo_lib::FTempfile &tempfile, strptr prefix);
    //     (user-implemented function, prototype is in amc-generated header)
    // void fildes_Cleanup(algo_lib::FTempfile &tempfile); // dmmeta.ffunc:algo_lib.FTempfile.fildes.Cleanup

    // Interpret REDIRECT and return the resulting unique fd, closable with close(), or
    // -1 when no redirect applies.  Redirects: >file (write), <file (read), >>file
    // (append), >&fd and <&fd (point at fd).
    int CreateRedirect(strptr redirect);

    // True if REDIRECT names a filesystem path.  A pipe "|" or an fd dup "<&N"/">&N" is
    // internal plumbing, so _ToCmdline/ProcToCmdline omit it.
    bool RedirectFileQ(strptr redirect);

    // Close FD if it holds a valid descriptor (value>=0), then mark it invalid.
    // No-op when FD is already invalid.
    void Close(algo::Fildes &fd);
    bool IpmaskValidQ(const strptr ipmask);

    // Return TRUE if current user is root.
    // #AL# is this more correct than checking that effective uid is 0?
    bool RootQ();

    // Return the name of the user running this command, or of the original user under sudo.
    tempstr EffectiveUser();

    // if OWN_FD is cleared, clean up file descriptor before it is closed
    //     (user-implemented function, prototype is in amc-generated header)
    // void file_Cleanup(algo_lib::InTextFile &file); // dmmeta.ffunc:algo_lib.InTextFile.file.Cleanup

    // Send signal SIG to each process in the child tree of PID, in post-order, and to PID
    // itself when KILL_TOPMOST.  Return the number of processes signaled.  A failing
    // kill() prints an error and does not throw.  Linux only.
    int KillRecurse(int pid, int sig, bool kill_topmost);

    // Read the hex digits of STR into RESULT, as /proc writes an address or capability
    // set.  Return TRUE when STR was one or more hex digits only.
    bool ReadHexU64(algo::strptr str, u64 &result);

    // The directory of this host's shared memory segments.  Every lib_ams segment is a
    // file here, and the free space of its filesystem bounds them.  It is RAM-backed: a
    // tmpfs at /dev/shm on Linux, a RAM disk at /Volumes/shm on macOS, which has no tmpfs.
    algo::strptr ShmDir();

    // Make sure the segment directory exists, mounting it where this process can, and
    // return whether it exists.  The cluster supervisor and the test runners call it before
    // making segments.
    // Linux has the tmpfs already.  On macOS any account may create and mount a RAM
    // disk, so one of BYTES (default 8 GiB, for a host that many test runs share) goes to
    // /Volumes/shm, mode 1777, hidden from Finder (ShmDiskMount).  The first caller after a
    // boot sets the size, and a later caller uses the disk it finds, whatever its size.  It
    // records no owners because only root can turn ownership on; a managed host mounts one
    // with owners at boot, and atf_ci -reap sweeps only a disk that records them.
    // Supervisors and runners start at once, so the check and the mount run under an
    // exclusive lock on a file in /tmp, and the check repeats under the lock.
    bool ShmDirMount(i64 bytes = i64(8) << 30);

    // Take back the effective uid this program started with, the owner of a set-user-id
    // file, so the next system call runs with that owner's rights.  algo_lib::Userinit
    // gave the uid up at start; call algo_lib::PrivDrop right after the call returns.
    // Without the bit this changes nothing; off Linux it does nothing.
    void PrivRaise();

    // Give up the effective uid that algo_lib::PrivRaise took back, so later calls run
    // with the rights of the user who started the program.  Stop the program when the
    // kernel refuses, since a program left privileged would act for a caller it cannot
    // vouch for.  A real uid of root keeps the effective uid, because a root parent that
    // set only its effective uid before exec would make a drop to the real uid root.
    void PrivDrop();

    // Read where the kernel holds PID: its state letter into STATE (R running, S
    // sleeping, D uninterruptible sleep, T stopped, Z zombie) and the kernel function it
    // waits in into WCHAN, empty while it runs.  Return TRUE when the state was read;
    // FALSE, with both empty, for a gone pid or a platform with no /proc.
    // A process in D takes no signal, SIGKILL included, until its call returns, so these
    // two figures tell a slow death from an impossible one.  Neither file takes the
    // process's memory lock, so asking about a stuck process does not get stuck.
    // The state is the first word after the last `)` of the stat line, because comm may
    // hold spaces and parentheses.  A wchan of `0` means not waiting.
    bool ProcKernelState(int pid, algo::cstring &state, algo::cstring &wchan);

    // Return TRUE when process PID is on its way to a core of signal SIGNO: the kernel reports it
    // writing a core (CoreDumping), or, unless DUMPING asks for that alone, SIGNO is pending or
    // caught and blocked, which is how it reads while its handler runs.  A SIGKILL in that time
    // cuts the core short, so a caller that would re-kill a process lets this one finish.  FALSE
    // for a gone pid, one that ignores SIGNO, and a platform with no /proc.
    bool CoreDumpQ(int pid, int signo, bool dumping = false);

    // Return the name of the program process PID runs, as the kernel keeps it, or "" when
    // PID is gone.  Linux reads /proc/<pid>/comm; macOS uses libproc.
    tempstr GetProcName(i32 pid);

    // Return the start time of process PID, or "" when PID is gone.  A pid the kernel gave to
    // another process starts at another time, so pid and start time name one process.  Linux
    // reads field 22 of /proc/<pid>/stat in clock ticks: the fields after the last `)` start at
    // field 3, since the command name may hold spaces and parentheses.  macOS uses libproc.
    tempstr GetProcStart(i32 pid);

    // Append the id of every process on the host to PID.  Linux lists the numeric
    // directories of /proc; macOS uses libproc.
    void ListProcPid(algo::U32Ary &pid);

    // Return the environment of process PID as NUL-ended `name=value` entries, or empty
    // for a gone or zombie process, an unreadable one, or an unsupported platform.
    // Linux reads /proc/<pid>/environ.  macOS uses sysctl KERN_PROCARGS2, whose buffer
    // holds the argument count, the path, NUL padding, the arguments, then the environment.
    tempstr GetProcEnviron(int pid);

    // Return directory of the worktree named NAME (empty name -> empty result)
    tempstr WtDir(algo::strptr name);

    // Return directory of the sandbox named NAME, below the checkout that makes it (empty name
    // -> empty result).  A sandbox lives under temp/, since it holds only what a reset makes again.
    tempstr SandboxDir(algo::strptr name);

    // Shrink the checkout at DIR, a sandbox, to its source and programs: build directories lose
    // their objects, and temp/sandbox/, temp/ and wt/ lose every entry no process works in, so a
    // busy sandbox keeps only itself.  A TOOL.keep line names each kept entry.  Source stays, so a
    // strip loses no work.
    void StripCheckout(strptr dir, strptr tool);

    // Give the checkout at DIR, cut from the current directory (a branch worktree, a worktree
    // sandbox), a symlink to each dataset attached under run/ of the current directory, so a
    // tool there reads the same rows at its default -invdir.  Return false, with an
    // algo_lib.runlink line, when a link cannot be made; true when every one stands or none is
    // attached.  run/ is gitignored, so git gives DIR none of them.  The link names the
    // resolved path, whether the attachment is a symlink or a clone, since a relative target
    // would name another directory.  An entry DIR holds that resolves (a link made earlier, a
    // file git checked out) stays; a dangling one is replaced.  A dot entry (run/.empty) is git's.
    bool LinkRunMaybe(strptr dir);

    // Append to PATHS each lock file in ADMIN, the admin dir of a linked git worktree
    // (.git/worktrees/<name>), that a killed git command can leave there: every *.lock and
    // logs/*.lock.  A stale one fails the next git command that takes it (git commit takes
    // MERGE_RR.lock under rerere.enabled).  The common dir's locks, which every worktree takes,
    // lie outside ADMIN.  An ADMIN with no commondir file is no linked worktree's, and adds none.
    void ListGitLocks(strptr admin, algo::StringAry &paths);

    // True when the current directory is in a worktree or a sandbox and not the main checkout.
    // A linked worktree's .git is a gitdir-pointer file, the main checkout's a directory.  A
    // cow-farm sandbox has its own .git directory, so its temp/sandbox/ path component finds it.
    bool WorktreeQ();

    // True when TEXT is a pattern: it holds a `%`, which no project path, account name or
    // directory contains.
    bool PatternQ(algo::strptr text);

    // True when VALUE is what PATTERN names: VALUE itself, or, for a pattern (see
    // PatternQ), any value the sql-style pattern matches, `%` standing for any run of
    // characters, `/` included.
    bool MatchPatternQ(algo::strptr pattern, algo::strptr value);

    // Enter sandbox directory remember previous directory
    void PushDir(algo::strptr dir);

    // Change to the directory that was current before sandbox mode.  Balance with PushDir.
    void PopDir();

    // Global initializer, called from algo_lib::FDb_Init
    //     (user-implemented function, prototype is in amc-generated header)
    // void errns_Userinit(); // dmmeta.ffunc:algo_lib.FDb.errns.Userinit
    void UpdateRate(algo::I64Rate &rate, i64 val);

    // For InlineOnce and TimeHookOnce steps, break out of the enclosing while loop over
    // timeouts.  Call it when the step learns that no further progress is possible.
    void EndStep();

    // Return whether PID, the value of ALGOFATALPID, is the pid of this process as it sees it, which
    // the spawn of a child its supervisor reaps wrote at the exec (algo_lib.Spawn.pidenv).  An exec
    // keeps the pid, so a process the child runs in place (bash -c running one command) passes; any
    // fork changes it, so a descendant fails, whoever its parent becomes.
    bool FatalPidQ(algo::strptr pid);

    // Return DIR/<PID>.<EXT>, a file the death of host pid PID leaves in the supervisor's fatal
    // directory: EXT fatal names its record, EXT core the directory its core lands in.  The child,
    // its relay and the reap name each file by this function.
    tempstr GetDeathFile(algo::strptr dir, int pid, algo::strptr ext);

    // Return the separate debug file of the binary at PATH: <dir>/.debug/<file>.debug, where the Linux
    // link writes it, -clean deletes it, and a packer finds it from the binary's path.
    tempstr GetDebugfile(algo::strptr path);

    // Prepare this process's library state before the arguments are read: drop a
    // set-user-id owner's uid, arm the fatal path, and install the signal handlers.
    // A set-user-id program starts as the file owner with caller-chosen arguments,
    // environment and directory, so a parse error over a path linked to a root-only
    // file would print it.  So the first statement takes the caller's uid and keeps the
    // owner's as the saved uid, before the fatal record, the arguments or any input is
    // read; algo_lib::PrivRaise restores the owner's uid around one system call.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Userinit(); // dmmeta.ffunc:algo_lib.FDb._db.Userinit

    // Ask the terminal PROMPT for a secret into OUT, not shown as typed.  False, with
    // OUT empty, when stdin is not a terminal; the caller should stop and say so.
    bool ReadMasked(algo::strptr prompt, algo::cstring &out);

    // Ask the terminal PROMPT for an echoed answer into OUT; false, with OUT empty, when
    // stdin is not a terminal.  Pair it with ReadMasked: both read the descriptor
    // directly, so a plain answer never swallows the secret typed after it.
    bool ReadPlain(algo::strptr prompt, algo::cstring &out);

    // Return the name of the kernel interface holding ipv4 address IP, or empty.  The
    // address finds an interface that the inventory knows by another name.
    tempstr KernelIntf(algo::strptr ip);

    // -------------------------------------------------------------------
    // cpp/lib/algo/line.cpp -- Line processing
    //

    // Read the next line from FILE into RESULT.  Return FALSE at end of file or on a read
    // error.  A partial line at the end of the file is returned.  Usage:
    // for (strptr line; ReadLine(file,line); ) {
    // <do something with LINE>
    // }
    bool ReadLine(algo_lib::InTextFile &file, algo::strptr &result);

    // -------------------------------------------------------------------
    // cpp/lib/algo/lockfile.cpp -- Lock file
    //

    // Write the pid to file NAME and lock it with flock(), updating LOCKFILE.  Return
    // TRUE on success.  FAIL_OK false makes an error throw with the description in the
    // text (the function then always returns true); otherwise
    // algo_lib::_db.errtext (DetachBadTags()) holds it.  A nonzero WAIT_TIMEOUT blocks up
    // to that many seconds before failing.  The lock holds only on the file NAME names when the
    // call returns, so a holder that unlinks NAME at its cleanup (FLockfile.keep false) never
    // leaves a waiter on a file nobody else can reach.
    // The lock opens no symlink or special file, and in a directory that another account
    // writes no hard-linked file, so such a lock path reaches only a file of its own.
    bool LockFileInit(algo_lib::FLockfile &lockfile, strptr name, algo::FailokQ fail_ok = algo::FailokQ(false), algo::UnDiff wait_timeout = algo::UnDiff());

    // Write the pid of the calling process, the one that took the lock on LOCKFILE, to
    // LOCKFILE.  On error set the error text and return false.
    // NOTE: the pid in the file stays the lock taker's: GetLockHolderPid trusts the file only
    // where it agrees with the taker that /proc/locks records, so a forked child that
    // rewrote it would make a stop signal nothing.
    bool WritePid(algo_lib::FLockfile &lockfile);

    // Return the pid stored in lock file FNAME, or 0 on failure.
    pid_t LockFileRead(strptr fname);

    // Return true when some process holds the flock that LockFileInit takes on the
    // file NAME.  The test takes a shared lock without waiting and drops it at once,
    // so it disturbs no holder.  A missing file is held by nobody.
    bool LockHeldQ(strptr name);

    // Append to PIDS the pid of each process that holds an flock on file NAME, in
    // the order of /proc/locks, which lists a lock by its file's device and inode
    // under the pid of the process that took it; a forked child sharing the lock
    // adds no pid, and a waiter holds nothing.  Off Linux, or when NAME is
    // missing, PIDS gets nothing.
    void ListFlockPid(strptr name, algo::U32Ary &pids);

    // Return the pid of the live process that holds the flock on the file NAME, as
    // the procfs mounted at /proc numbers it, or 0 when nobody holds the lock or the
    // holder cannot be named for certain.  A pid this returns is safe to signal.
    //
    // Both records that name a holder speak in the pid namespace of a procfs mount,
    // and each can be wrong alone.  The file holds the pid that LockFileInit wrote,
    // which is GetHostPid: the writer's pid as the procfs at its /proc numbered it.
    // Say two containers share a directory, each with its own /proc, and the first
    // one's supervisor holds a lock file there with pid 41 in it: pid 41 in the
    // second container is an unrelated process.  The kernel's /proc/locks lists each
    // flock under the pid of the process that took it, translated into the pid
    // namespace of the procfs mount being read.  When that namespace is the host's
    // initial one, which it is for any process that mounts the host's /proc, the
    // table keeps the taker's pid after the taker exited and the pid went to another
    // process.  In a child namespace's own procfs, a taker the namespace cannot see,
    // or one that has exited, has no line.  A process that forks after it locks a
    // file leaves the lock with its child and its own pid in the table, so the table
    // can name a dead or reused pid.
    //
    // So on Linux the holder is named only when both records agree: the pid of the
    // /proc/locks line whose device and inode are NAME's equals the pid in the file,
    // and that pid runs.  The process then took the lock itself and recorded itself,
    // in the same procfs's numbering.  Off Linux there are no pid namespaces, and the
    // holder is the pid in the file while the lock is held.
    i32 GetLockHolderPid(strptr name);

    // Return true when the process PID is proven to be one particular process: its
    // program's file is named EXE, its arguments carry the flag FLAG with the value
    // VALUE, and the directory it runs on is DIR.  The directory it runs on is the
    // value of its flag DIRFLAG, resolved against its working directory, or the
    // working directory itself when it has no such flag.  A flag counts in either
    // form ReadArgv takes, `-flag:value` or `-flag value`.  Return false when any of
    // these cannot be read, as for a process in another pid or mount namespace, or
    // off Linux.
    //
    // A pid read from a file names a process only while that process lives, and the
    // kernel hands the number to whatever starts next.  A name alone does not prove
    // it either, since a host runs many programs of one name.  The arguments and the
    // directory do: a server that runs with -name:alpha on this directory is this
    // directory's alpha, and the same server run as another name, or another program
    // that got the pid, fails the check.
    bool ProcRunsQ(i32 pid, strptr exe, strptr flag, strptr value, strptr dirflag, strptr dir);

    // -------------------------------------------------------------------
    // cpp/lib/algo/mmap.cpp -- Mmap wrapper
    //

    // Give the system back the physical pages of the whole pages inside MEM..MEM+SIZE and
    // keep the addresses mapped: the process's resident set falls, and a later write to
    // the range faults in a zeroed page.  The partial page at either end keeps its bytes.
    // A range in a block the base allocator mapped on huge pages (sbrk_HugeQ) keeps its
    // pages: Linux 5.18 and later accepts the advice on a hugetlb mapping and zaps the
    // pages, and the next write to the block, such as the pool's free-list link, takes a
    // fresh huge page from the node's pool and raises SIGBUS when the pool is empty.  A
    // block of the same allocator past its huge-page ceiling lies on ordinary pages and
    // gives them back.  Advice on part of a transparent huge page splits it, and the small
    // pages outside the range stay resident.  A pool that frees the block afterwards writes
    // its free-list link into the block's first page, so a caller leaves that page out of
    // the range: a write into an advised range on a transparent huge page faults in a whole
    // new huge page, and the resident set does not fall.  A call that gives pages back
    // counts in trace.n_release_page, one that keeps a huge-page block's in n_release_skip.
    // Return the number of bytes given back.
    u64 ReleasePages(void *mem, u64 size);

    // User-defined cleanup function for MMAP.MEM
    //     (user-implemented function, prototype is in amc-generated header)
    // void mem_Cleanup(algo_lib::Mmap &mmap); // dmmeta.ffunc:algo_lib.Mmap.mem.Cleanup

    // Attach mmapfile MMAPFILE to FD and return success.
    // The mapping is MAP_SHARED and PROT_READ, so it tracks writes by another handle.
    // MAP_PRIVATE would differ by platform: Linux lets a later file write through, Darwin
    // does not.
    bool MmapFile_LoadFd(MmapFile &mmapfile, algo::Fildes fd);

    // Attach mmapfile MMAPFILE to FNAME and return success.
    bool MmapFile_Load(MmapFile &mmapfile, strptr fname);

    // -------------------------------------------------------------------
    // cpp/lib/algo/msgfmt.cpp
    //

    // Return STR cut to about LIM characters with the middle replaced by its CRC32:
    // abcabcabcabc [CRC:12345678] xyzxyzxyzxyz
    // The characters are unquoted, so pass the result through Keyval or strptr_ToSsim.
    // The result may run about 20 characters past LIM.
    algo::tempstr LimitLengthCRC(algo::strptr str, int lim);

    // Append to OUT the indentation of the message FMT is printing, two spaces per level.
    void MsgFmt_Indent(algo::MsgFmt &fmt, algo::cstring &out);

    // Append LENGTH, the printed message's length, to OUT when FMT asks for lengths.
    void MsgFmt_Showlen(algo::MsgFmt &fmt, u32 length, algo::cstring &out);

    // Return the printed form of DATA, the bytes of field NAME.  An h_convert hook on FMT
    // receives NAME and the bytes in convert_field and convert_val and leaves the printed
    // form in convert_val, to decode a field whose bytes are a struct.  Without a hook
    // the bytes print as they are.
    algo::strptr MsgFmt_Convert(algo::MsgFmt &fmt, algo::strptr name, algo::strptr data);

    // Append DATA, the bytes of stripped layer field NAME, to OUT followed by a colon, as
    // the prefix of what the layer nests.  A stripped keyed record reads key:value.
    void MsgFmt_PrintPrefix(algo::MsgFmt &fmt, algo::strptr name, algo::strptr data, algo::cstring &out);

    // Append DATA, a byte field named NAME, to OUT.  A short value that fits prints as an
    // attribute of the message's line (data:hello); a longer one prints below the
    // message, quoted and cut to the payload limit.  With FMT.STRIP > 0 the bytes print
    // whole and unquoted, for a reader that wants the payload alone.
    void MsgFmt_PrintBytes(algo::MsgFmt &fmt, algo::strptr name, algo::strptr data, algo::cstring &out);

    // -------------------------------------------------------------------
    // cpp/lib/algo/prlog.cpp -- prlog macro
    //

    // Make Prlog escape each line written to a terminal, so remote text shows and the
    // terminal acts on none of its bytes.  The escape is on for stdout and for stderr each
    // when that fd is a tty, or for both when FORCE is set; output to a pipe or a file
    // keeps its bytes.  A tool that prints bytes a remote party wrote calls this in Main.
    void EscapeTerm(bool force);

    // Enable or disable logcat tracing per trace expression WHAT, a comma-separated list
    // of logcat regexes, e.g. a,b,c.  A component may be a pair a:<filter>, where the
    // optional regex <filter> may start with ! for a negative match.  Components
    // 'timestamps', 'verbose' and 'debug' control those flags.  payload_lim:N is not a
    // category: it sets algo_lib::_db.payload_lim, the payload bytes a trace line prints
    // before summarizing the rest.
    // Every executable applies its -trace option through this function from the generated
    // ReadArgv and forwards the expression to the commands it starts.
    // Return the number of components that matched something.
    int ApplyTrace(algo::strptr what, bool enable = true);

    // Enable or disable log category NAME with regex FILTER, where a leading ! omits
    // matching lines.  Return the number of logcats affected, and mark each changed one
    // with algo_lib::_db.clock.
    int ApplyTrace(algo::strptr name, algo::strptr filter, bool enable = true);

    // Filter STR for output on LOGCAT: it must match FILTER and not NEGFILTER, and an
    // empty filter matches all.  ApplyTrace configures both.  With throttling on LOGCAT,
    // block the message when more than MAXMSG print within WINDOW secs; the counter
    // resets every WINDOW secs.
    // The count is of messages this category matched, not printed.  Counting only printed
    // ones freezes the count at the cap, so the suppressed tally reads zero and the
    // operator is never told the trace is lossy.  TOTMSG counts messages that went out.
    bool LogcatFilterQ(algo_lib::FLogcat &logcat, algo::strptr str);

    // -------------------------------------------------------------------
    // cpp/lib/algo/proc.cpp
    //

    // Write the line counters this process has accumulated to its .gcda files and zero them, so a
    // later write or the exit adds only what runs after.  A coverage build writes the counters at exit
    // and in its wrapper of each exec call; call this where the process is about to lose the right
    // to write them before either (a SIGKILL, a jail's switch of user, Landlock or environment), or
    // its lines read as never run.  Compiles to nothing outside a coverage build.
    void CovFlush();

    // Build a shell-legible rendering of the command line and redirects, for logging.
    // Args are separated by two spaces so a value that itself contains a space stays
    // visually distinguishable from the gap between args.
    tempstr ProcToCmdline(algo_lib::FProc &proc);

    // Choose, in the parent, what the child of SPAWN gets as descriptor DST_FD (0, 1 or 2), from the
    // redirect string REDIRECT.  Return 0, or -1 with the errno in spawn.err, and then SpawnStart
    // makes no child.
    //
    // An empty REDIRECT keeps the descriptor the child inherits.  `|` makes a pipe: the child gets one
    // end, and PIPE_END gets the other, the write end for DST_FD 0 and the read end for 1 and 2.
    // `<&N`, `>&N` and `>>&N` with N of 0, 1 or 2 give the child what it gets as N, so a caller that
    // redirects 0, 1 and 2 in that order merges stderr into a stdout pipe with `>&1`.  A larger N is
    // the parent's own descriptor.  `<file`, `>file` and `>>file` open the file.
    //
    // Each descriptor this opens closes at exec, and SpawnStart closes the parent's copy of the
    // child's end, so neither a later child nor the parent holds it by accident.  The child parses
    // nothing, because a child that shares its parent's memory may not allocate.
    int SpawnRedirect(algo_lib::Spawn &spawn, strptr redirect, int dst_fd, algo::Fildes &pipe_end);

    // Make SPAWN ready for a child to read in place: resolve its path against PATH, and end the path,
    // every arg and every environment entry with a zero byte.  SpawnStart calls this in the parent.  A caller that makes the
    // child some other way calls it before the fork.
    void SpawnPrep(algo_lib::Spawn &spawn);

    // Restrict the calling process to the CPUs of CPUS and return true.  Return false with errno
    // set when the kernel refuses the mask (EINVAL: no CPU of it in the cpuset) or a CPU lies past
    // CPU_SETSIZE (EINVAL).  It allocates nothing, so a spawned child calls it before its exec.
    bool SetAffinityMaybe(algo::I32RangeAry &cpus);

    // Replace OUT with the CPUs the calling process may run on, as ascending ranges; empty where
    // the system keeps no affinity (macOS).
    void GetAffinity(algo::I32RangeAry &out);

    // Return how many distinct CPUs CPUS names; a range repeated or overlapping counts once, and a
    // CPU past CPU_SETSIZE is not counted.
    i32 CpuCount(algo::I32RangeAry &cpus);

    // Replace OUT with the CPUs of FROM that DROP does not name, as ascending ranges.  A CPU past
    // CPU_SETSIZE is dropped from the result.
    void CpuSubtract(algo::I32RangeAry &from, algo::I32RangeAry &drop, algo::I32RangeAry &out);

    // Replace OUT with the CPUs that A or B names, as ascending, merged ranges.  OUT may be A or
    // B.  A CPU past CPU_SETSIZE is dropped from the result.
    void CpuUnion(algo::I32RangeAry &a, algo::I32RangeAry &b, algo::I32RangeAry &out);

    // Append the CPUs of CPUS to OUT as the hex mask the kernel reads from
    // /proc/irq/default_smp_affinity and /sys/devices/virtual/workqueue/cpumask: 32-bit groups,
    // most significant first, separated by commas, as many groups as the highest CPU needs ("0" for
    // an empty set).  A CPU past CPU_SETSIZE is dropped.
    void CpuMaskPrint(algo::I32RangeAry &cpus, algo::cstring &out);

    // Turn this process, a child made for SPAWN, into the program that SPAWN names.  On success it
    // does not return.  On failure it returns the errno of the step that failed, and the caller exits
    // with code 127.
    //
    // In order, the child resets its signals, sets the death signal, joins its process group, sets
    // its alarm, its CPU limit, its memory limit and its CPU affinity, gives descriptors 0, 1 and 2 their sources, closes every other
    // descriptor when spawn.closefd asks, and execs.  It makes system calls only, it writes nothing
    // but its own stack, and it changes only state that is its own: the memory map, and every flag
    // that lives on it, is the parent's.  A child made by SpawnStart shares its parent's memory until the
    // exec, so any other write would land in the parent, and an allocation would take a block the
    // parent never gets back.  argv and envp are built on this stack from the strings SpawnPrep ended.
    //
    // A signal sent to the child before the reset waits for it.  The parent blocked every signal
    // before the child existed, and ResetChildSignal unblocks them only once each has its default
    // disposition or is ignored.  So a parent's handler never runs in the child, where it would run
    // the parent's code on the parent's data.  The death signal is bound to the parent that made the
    // child.  A parent that died before the child set it leaves the child with another parent, and
    // the child then stops with ESRCH.  A spawn.ppid of 0 skips that test.
    int SpawnExec(algo_lib::Spawn &spawn);

    // Close the parent's copies of the descriptors that SpawnRedirect opened for the child of SPAWN.
    // SpawnStart calls this once the child has exec'd.  A caller that makes the child some other way
    // calls it after the fork.
    void SpawnCloseFd(algo_lib::Spawn &spawn);

    // Start the child that SPAWN describes, and return its pid, or -1 when no child was made.  The
    // call returns once the child has exec'd or failed to.  spawn.err then holds the errno of the step
    // that failed, or 0, and spawn.pid the pid.  A child that failed after it was made exits with code
    // 127, and the caller reaps it as it reaps any other.  A spawn.err that a SpawnRedirect left
    // stands, and no child is made.  Either way the parent's copies of the descriptors that
    // SpawnRedirect opened for the child are closed before this returns.
    //
    // Say a process holds its pools on private huge pages and forks to run a command.  The child's
    // first write to any pooled byte, such as the pid the fork returned or a zero ending an arg,
    // copies a huge page.  The copy needs a free page from the host's pool at that instant, and on a
    // host whose pool other processes drained the kernel answers with SIGBUS.  The child dies before
    // it execs.  A child that copies no page asks the pool for nothing.  So on Linux the child is made
    // with clone(CLONE_VM|CLONE_VFORK).  It runs on a stack of its own in the parent's memory, and the
    // parent's thread waits until the child has exec'd or exited.  The stack holds argv and envp, so
    // its size is a fixed floor plus a pointer per arg and per environment entry.  Off Linux there are no hugetlb pools, and the child is
    // forked.
    //
    // The child reports a failed step through a pipe that closes at exec, on every platform.  The
    // memory it shares with its parent cannot carry the report, because valgrind makes such a clone
    // a fork, and the child's write would then land in the child's own copy.  The parent reads the
    // pipe once the child has exec'd or exited, so the read finds the errno or the end of the pipe at
    // once.  The pipe's write end sits above 2, where no dup2 onto a standard descriptor reaches it,
    // and the child keeps it open when it closes every other inherited descriptor.
    //
    // A launcher that runs many commands at once, each with its output files open, can sit at its
    // descriptor limit.  A spawn makes its child there all the same, with no pipe, as a fork did:
    // the child needs no descriptor of the parent's to exec, and only a failed exec loses its errno,
    // showing as exit code 127 alone.
    int SpawnStart(algo_lib::Spawn &spawn);

    // Start the subprocess of PROC if it is not already running and return 0, or the errno when
    // no child was made.  The parent describes the whole child (argv, descriptors, group, memory
    // limit, CPU mask) in an algo_lib::Spawn, and SpawnStart makes a child that runs it in the
    // parent's memory; with PROC.reaper the child runs under an init that kills every descendant
    // with it (ProcStartReaper).  PROC.cmdpid gets the host pid of the command.  For each
    // redirect set to "|", make a pipe and expose the parent's end on PROC (to_stdin /
    // from_stdout / from_stderr).  To merge stderr into the stdout pipe, set fstdout="|" and
    // fstderr=">&1".  A child that fails to exec is logged here, in the parent, and exits with
    // code 127.  Under _db.watch_pgroup, a child whose group no watcher took is killed
    // (WatchGroupMaybe) and reaped, and the return is EPIPE.  Nothing on this path throws: amc
    // declares each generated Start and Exec that calls ProcStart nothrow, so a throw here ends the
    // process in std::terminate.
    int ProcStart(algo_lib::FProc &proc);

    // Wait for the subprocess to exit.  Close to_stdin first so the child sees EOF; wait
    // (restarting on EINTR), store the status, clear the pid, close the read ends.  Drain
    // from_stdout / from_stderr before calling, to avoid deadlock.
    void ProcWait(algo_lib::FProc &proc);

    // Reap the subprocess if it already exited, without waiting.  TRUE when it is no
    // longer running, and then its status is stored and its pid cleared so ProcExitCode
    // answers for it; FALSE while it runs.  A step calls this because a step may not
    // block and ProcWait does.  A never-started proc reads as not running; proc.status is
    // -1 when ProcStart failed to fork or exec.  The caller drains pipes; this closes none.
    bool ProcReapQ(algo_lib::FProc &proc);

    // Kill the subprocess with SIGKILL and reap it; no-op when not running.  A pgroup
    // child dies with its descendants; a reaper child's init kills every descendant.
    void ProcKill(algo_lib::FProc &proc);

    // Replace this process with the program of PROC.args, searching PATH for a relative args[0],
    // as a tool that hands its process over does.  Return -1 only when the exec fails; errno says why.
    // The process keeps its own descriptors, limits and process group.
    int ProcExecv(algo_lib::FProc &proc);

    // Start the subprocess and wait for it; return its wait() status.
    int ProcExec(algo_lib::FProc &proc);

    // Execute the subprocess; throw an algo_lib.exec error when the child exits nonzero
    // (DescribeWaitStatus supplies the comment).
    void ProcExecX(algo_lib::FProc &proc);

    // Decode the last wait() status into the child's exit code, or -1 if a signal killed
    // it or it is not reaped.
    int ProcExitCode(algo_lib::FProc &proc);

    // Return whether this process runs in a container: /.dockerenv marks docker,
    // /run/.containerenv podman, and the kubelet sets KUBERNETES_SERVICE_HOST in a pod.
    bool ContainerQ();

    // Return the remedy for a host that refused an incarnation's namespaces; CONTAINER
    // says whether the process runs in a container (ContainerQ).
    // Docker's default seccomp profile refuses `unshare` without CAP_SYS_ADMIN, and a
    // host whose AppArmor restricts unprivileged user namespaces refuses the namespace.
    // The sysctl for the second does nothing in a container, where seccomp applies first.
    // So in a container the remedy names a profile that allows only the one unshare an
    // incarnation makes.  A call lltui confines with Landlock cannot write
    // /proc/self/uid_map, and every process it starts inherits the confinement, so
    // either remedy says that only a person, from a terminal, runs the command there.
    algo::strptr GetReaperRemedy(bool container);

    // Fork a child that creates an incarnation's user and pid namespaces, as ReaperFork's
    // relay does, wait for it, and return whether it succeeded.  Off Linux return true.
    // A host that refuses the namespaces runs no userproc, and the relay learns it after
    // the create was answered.  So a supervisor calls this once at boot, and the cluster
    // places userprocs only where it is true.
    bool ProbeReaper();

    // Make this freshly forked child the relay of a new incarnation, and return in a
    // grandchild, the command, which goes on to exec.  The relay never returns.
    // A command may fork descendants that leave its process group with setsid or are
    // adopted by the host's init, which a group kill and the first child's death signal
    // miss.  So the incarnation runs in its own pid namespace.  The relay creates it and
    // its first child, the init, is pid 1.  When pid 1 exits, the kernel SIGKILLs every
    // process left, and none can leave.  Death signals chain the namespace to the
    // supervisor: its death kills the relay, and the relay's kills the init.  The init
    // forks the command as pid 2, because pid 1 ignores signals it has no handler for.
    // The relay leads its own process group and ignores every signal it can.  The command
    // restores default dispositions, then writes its host pid to REPORT_FD, a pipe the
    // parent reads, and returns.  Until the reset the command ignores what the relay
    // ignores, so the report marks the moment a signal can reach it.  The relay and init
    // close every other descriptor.  A host that refuses the namespaces
    // gets no incarnation: the relay writes the reason to its death record in FATALDIR, the
    // directory the spawner gave the command, and exits 127,
    // as a failed exec does, and the parent's read sees EOF.
    // Off Linux this child is the command: it reports its own pid and returns at once.
    void ReaperFork(int report_fd, algo::strptr fataldir);

    // Ask the relay of an incarnation, process PID, to send SIG to its command.  Return
    // 0, or -1 with errno set.  GROUP sends SIG to every process of the incarnation;
    // otherwise to the command alone.  SIGKILL ends the whole namespace whatever GROUP
    // says: the relay kills the init and waits, so its reap says the incarnation is gone.
    // A SIGSTOP to the group stops the relay too, so a SIGKILL request is preceded by a
    // SIGCONT to the relay.  Without a relay, SIG goes to PID or its group.
    int ReaperSignal(int pid, int sig, bool group);

    // On destruction of an FProc, kill and reap the child for forward progress.
    //     (user-implemented function, prototype is in amc-generated header)
    // void pid_Cleanup(algo_lib::FProc &proc); // dmmeta.ffunc:algo_lib.FProc.pid.Cleanup

    // Return the parent pid of process PID, or 0 when it cannot be read.  Linux reads
    // /proc/<pid>/stat, whose fourth field follows the command name in parentheses; another host
    // asks ps.
    i32 GetParentPid(i32 pid);

    // Return one line per path a running process holds: pid, tab, path.  A process holds its
    // current directory and executable, and with OPENFILE its open files too.  Linux reads the
    // links under /proc; another host asks lsof, whose -F lines name a pid (p) and its paths (n).
    tempstr GetProcPath(bool openfile);

    // True when PATH is DIR or lies inside it; both are absolute.
    bool PathInsideQ(strptr path, strptr dir);

    // Return the pids, separated by commas, of the processes whose path in PROCPATH (lines of
    // pid, tab, path, as GetProcPath prints them) lies inside the absolute directory DIR, each
    // once, leaving out those in SKIP (pids separated by spaces, with a space at either end).
    tempstr GetPathPid(strptr procpath, strptr dir, strptr skip);

    // Return one line per process working in the directory at DIR, as pid, ppid, age and cmd, or
    // "" when none.  A process works there when its current directory or executable lies inside
    // DIR.  With SKIP_CALLER, the calling process and every process above it are left out, since
    // they asked for the removal.  wt and sandbox call it before they delete a directory.
    tempstr GetHolder(strptr dir, bool skip_caller);

    // Have the watcher kill process group PGID BUDGET seconds from now, or, with a BUDGET of
    // 0, only once the calling process is gone, however it ends (_exit and SIGKILL included).
    // The group's own processes need no cooperation: a shell's background child, or a server
    // a shell forked, ends with its group.  A daemon that leaves the group (setsid) is the
    // caller's to end.  Return whether the watcher took the group.  When no watcher did (it failed
    // to start or is gone), kill the group now, so no started group runs unwatched, and drop the
    // socket, so the next call forks a fresh watcher; the process then exits nonzero, since a caller
    // may ignore the result.
    bool WatchGroupMaybe(i32 pgid, double budget);

    // -------------------------------------------------------------------
    // cpp/lib/algo/regx.cpp -- Sql Regx implementation
    //

    // A regx expression does not record which function read it (sql, shell, classic, acr,
    // partial, full), so print back the original expression as read.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Regx_Print(algo_lib::Regx &regx, algo::cstring &lhs); // dmmeta.cfmt:algo_lib.Regx.String
    // void RegxState_Print(algo_lib::RegxState &state, algo::cstring &lhs); // dmmeta.cfmt:algo_lib.RegxState.String

    // Check if REGX matches TEXT, return result
    bool Regx_Match(algo_lib::Regx &regx, algo::strptr text);

    // Find REGX in TEXT and return the range of matching chars, or an empty range.  REGX
    // must be parsed with "full:N".
    algo::i32_Range Regx_Find(algo_lib::Regx &regx, algo::strptr text, int start = 0);

    // True when PATTERN fits the longest pattern this process compiles to states
    // (algo_lib::_db.max_regx_len, 0 for any).  A server that compiles a pattern a peer sent
    // sets the bound, since matching costs a step per live state per character, and a pattern
    // of 60000 `%` against a thousand names takes most of a minute.
    bool RegxLenFitQ(algo::strptr pattern);

    // Compile INPUT, a pattern of regx style STYLE, into REGX.  FULL makes the pattern
    // match a whole subject; without it the pattern matches any part.
    // The pattern passes through two translators that amc writes from amcdb: the rewrite
    // of its style into the default syntax, and the normalizer, which escapes every
    // character that means itself and settles each malformed shape.  A browser runs the
    // same translators in TypeScript (ts/gen/algo_lib_regx.ts), so both match the same
    // strings.  A pattern the normalizer finds invalid, such as an unclosed group, leaves
    // REGX marked invalid, and it matches nothing; so does one longer than the process
    // compiles (RegxLenFitQ), which also sets algo_lib::_db.errtext to algo_lib.regx_too_long.
    void Regx_ReadStyle(algo_lib::Regx &regx, algo::strptr input, algo_lib::RegxStyle style, bool full);

    // Parse INPUT as a regex into REGX.  Supports:
    // \n,\r,\t,\a,\e,\v,\f   escaped chars
    // [..]                   char range, possibly negated
    // $, ^                   anchors
    // .                      any char
    // *, +                   repetition, one or more
    // (..)                   precedence grouping and capture groups
    // \d,\D,\w,\W,\s,\S      macros
    void Regx_ReadDflt(algo_lib::Regx &regx, algo::strptr input);
    void Regx_ReadShell(algo_lib::Regx &regx, algo::strptr input, bool full);
    void Regx_ReadSql(algo_lib::Regx &regx, algo::strptr input, bool full);
    void Regx_ReadAcr(algo_lib::Regx &regx, algo::strptr input, bool full);

    // Set REGX to match string INPUT literally
    void Regx_ReadLiteral(algo_lib::Regx &regx, algo::strptr input);

    // Add TERM, a pattern of style STYLE, as one alternative of a selection that ALT holds as
    // a list of patterns, each its alternatives joined by `|`.  TERM must form a valid
    // pattern alone (RegxAltValidQ), so alternatives compose.  TERM joins the last pattern
    // while the joined pattern stays within 64 KiB, and else starts a new one, so each
    // pattern, wrapped in a group or a flag, fits one argument of a child's command line,
    // which Linux caps at 128 KB.  A caller runs one command or one match per pattern of
    // ALT.  A TERM that forms no valid pattern alone, or passes 64 KiB alone, leaves ALT as
    // it was, sets algo_lib::_db.errtext to algo_lib.regx_alt_term, and returns false; the
    // caller refuses the run, since a pattern that selects nothing would let its tool run
    // over no rows and succeed.
    bool RegxAltAppend(algo::StringAry &alt, algo::strptr term, algo_lib::RegxStyle style);
    //     (user-implemented function, prototype is in amc-generated header)
    // bool Regx_ReadStrptrMaybe(algo_lib::Regx &regx, algo::strptr input); // dmmeta.cfmt:algo_lib.Regx.String

    // Print the state numbers of ARC, comma-separated, for a trace.
    algo::tempstr ToDbgString(algo::U32Ary &arc);
    algo::tempstr ToDbgString(algo_lib::RegxState &state, int index);
    algo::tempstr ToDbgString(algo_lib::Regx &regx);
    tempstr ToDbgString(algo_lib::RegxExpr *expr);
    tempstr ToDbgString(algo_lib::RegxParse &regxparse);

    // -------------------------------------------------------------------
    // cpp/lib/algo/replscope.cpp
    //

    // Print SCOPE as the variables it defines; the trie is a representation.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Replscope_Print(algo_lib::Replscope &row, algo::cstring &str); // dmmeta.cfmt:algo_lib.Replscope.String

    // Set variable KEY to VALUE.  SUBST: $-expand VALUE first, which runs only when VALUE
    // holds a dollar sign.
    // With a 'strict' Replscope, avoid Set(R, "$var", field.comment): a $ in the comment
    // makes the substitution fail and triggers an error.  Use
    // Set(R, "$var", field.comment, false);
    void Set(algo_lib::Replscope &scope, strptr from, strptr to, bool subst = true);

    // Append TEXT to OUT with $-substitution from SCOPE (non-NULL); EOL appends a newline,
    // so a caller building a value rather than a line passes false.
    void Ins(algo_lib::Replscope *scope, algo::cstring &out, strptr text, bool eol = true);

    // Enable comma-eating (default true)
    void eatcomma_Set(algo_lib::Replscope &scope, bool enable);

    // Perform $-substitutions in TEXT and return new value.
    tempstr Subst(algo_lib::Replscope &scope, strptr text);

    // Forget every variable SCOPE defines, and the storage their values occupy.
    void Reset(algo_lib::Replscope &scope);

    // -------------------------------------------------------------------
    // cpp/lib/algo/string.cpp -- cstring functions
    //

    // Read TEXT into a tuple, substitute variables in its key-value pairs, and return the
    // tuple written back as a string.
    tempstr Tuple_Subst(algo_lib::Replscope &R, strptr text);
    void RunCsvParse(algo_lib::CsvParse &csvparse);

    // -------------------------------------------------------------------
    // cpp/lib/algo/timehook.cpp
    //

    // Initialize recurrent time hook TH to run on the next scheduling cycle and every DELAY
    // clocks after.  NOTE: the 'delay' field of a recurrent timehook reschedules it.
    void ThInitRecur(algo_lib::FTimehook& th, algo::SchedTime delay) __attribute__((nothrow));

    // Schedule time hook TH to run on the next scheduling cycle and every DELAY clocks after.
    void ThScheduleRecur(algo_lib::FTimehook& th, algo::SchedTime delay) __attribute__((nothrow));

    // Schedule non-recurrent time hook TH to run at TIME, on the first scheduling cycle at or after it.
    void ThScheduleAt(algo_lib::FTimehook& th, algo::SchedTime time) __attribute__((nothrow));

    // Initialize non-recurrent time hook TH to run DELAY clock cycles from now.
    // NOTE: the 'delay' field of a non-recurrent timehook is ignored.
    // NOTE: this updates the scheduling clock to the current value.
    void ThScheduleIn(algo_lib::FTimehook& th, algo::SchedTime delay) __attribute__((nothrow));

    // -------------------------------------------------------------------
    // cpp/lib/algo/txttbl.cpp -- Ascii table
    //

    // Look up cell with specific coordinates.
    algo_lib::FTxtcell *FindCell(algo_lib::FTxttbl &txttbl, int row, int col);
    algo_TextJustEnum EvalJust(algo_lib::FTxttbl &txttbl, u32 col, algo_TextJustEnum just);

    // Add a cell with text TEXT to the given row.
    algo_lib::FTxtcell &AddCell(algo_lib::FTxtrow &txtrow, algo::strptr text, algo_TextJustEnum justify = algo_TextJust_j_auto);
    algo::cstring &AddCell(algo_lib::FTxttbl &txttbl);

    // Add new row to the table and return a reference to it
    algo_lib::FTxtrow &AddRow(algo_lib::FTxttbl &txttbl);

    // Add a column to the last row of the table and return it; the justification is
    // copied from the header row.
    algo_lib::FTxtcell &AddCellEx(algo_lib::FTxttbl &txttbl);

    // Add a column with text TEXT to the last row of the table.  JUSTIFY, if given, sets
    // the justification; otherwise it comes from the header cell.
    void AddCol(algo_lib::FTxttbl &txttbl, algo::strptr text, algo_TextJustEnum justify = algo_TextJust_j_auto);

    // Add a comma-separated list of columns to the table
    void AddCols(algo_lib::FTxttbl &txttbl, algo::strptr csv, algo_TextJustEnum justify = algo_TextJust_j_left);

    // Print table TXTTBL to STR, aligned, with color when the table or the terminal
    // asks for it.  A cell's text is escaped first when stdout is a terminal that
    // EscapeTerm marked.
    //     (user-implemented function, prototype is in amc-generated header)
    // void FTxttbl_Print(algo_lib::FTxttbl &txttbl, algo::cstring &str); // dmmeta.cfmt:algo_lib.FTxttbl.String

    // Print table TXTTBL as aligned markdown appended to STR, so it reads as a table in the
    // source as it does rendered.  The first row is the header, and the delimiter row gives
    // each column its header cell's justification: dashes for left, a trailing colon for
    // right, colons at both ends for center.  Cells pad to the column's width in
    // characters (the delimiter takes at least three) on the side justification says.  A
    // left-justified last column is not padded, so prose does not pad every row to the
    // longest paragraph.  Newlines in cells become '<br>'.
    void FTxttbl_Markdown(algo_lib::FTxttbl &txttbl, algo::cstring &str);

    // Return true when tuple NEXT cannot join the table whose first row is tuple FIRST, so a
    // new table starts at NEXT.  A table has one column per attr of its first row, and a row
    // of another type or attr count would put values under the wrong headers.  A tuple's
    // type is its head's name when it has one (`key:value` form), else the head's value.
    bool NewTableQ(algo::Tuple &first, algo::Tuple &next);

    // Add TUPLE to TXTTBL as one row with a cell per named attr.  The first tuple of an
    // empty table also adds the header row of upper-case attr names.  The head is a column
    // only when it has a name.  An empty value holds EMPTY, so a reader splitting a line on
    // blanks finds every column where the header says.
    void FTxttbl_AddTuple(algo_lib::FTxttbl &txttbl, algo::Tuple &tuple, algo::strptr empty);

    // Append to OUT the ssim tuples of TEXT, one per line, as aligned text tables.  A new
    // table starts at the first tuple and at each tuple that NewTableQ separates from the
    // table's first row, and a blank line ends each table.  A line that is not a tuple with
    // at least one attr is skipped.  An empty value prints as EMPTY.
    void SsimToTable(algo::strptr text, algo::strptr empty, algo::cstring &out);

    // -------------------------------------------------------------------
    // include/algo.inl.h -- Inline functions
    //

    // TRUE when LOGCAT may emit right now: the operator has it on and the throttle
    // is not suppressing the rest of its window.
    //
    // The two are separate fields because they are separate facts with separate
    // owners -- enabled is what the operator asked for, suppress is what the
    // throttle is doing about the current window -- and this is the one place that
    // combines them.  A caller testing only ENABLED would print through a throttle;
    // one testing only SUPPRESS would print a category nobody asked for.
    inline bool LogcatOnQ(algo_lib::FLogcat &logcat);

    // Tell the memory checker that a pool has just handed the program the SIZE bytes
    // at MEM, so that the checker accounts for that block from here on and reports it
    // if the program drops its last pointer to it.  MEM is the address the pool
    // returned and SIZE the size the caller asked for; a failed allocation passes
    // NULL, which the checker ignores.  In a build without the annotations the call
    // is nothing at all, so an allocator carries no trace of it.
    //
    // A pool takes one big block from its base pool and carves its records out of it,
    // so a checker that knows only about the big block sees a single live allocation
    // no matter which record leaked.  Marking each record moves the accounting to the
    // granularity the program allocates at, and the stack the checker then reports is
    // the one that asked for the record.
    //
    // The block is marked defined rather than undefined, which is the state pool
    // memory has anyway: a fresh block from the base pool is zeroed, and a recycled
    // record still holds whatever was last written into it.  Marking it undefined
    // would report a field read before anything wrote it, which is a real defect and
    // a different one from a leak, so it belongs to a change that goes looking for it.
    inline void MemcheckAlloc(void *mem, u64 size);

    // Tell the memory checker that the block at MEM, SIZE bytes long, is no longer one
    // the program holds -- either the pool has taken it back, or the pool is about to
    // carve it into records of its own and will mark those instead.  MEM is the
    // address a matching MemcheckAlloc marked, SIZE the size it marked; NULL is
    // ignored.  Nothing at all in a build without the annotations.
    //
    // The block stays readable and writable afterwards, and that is what lets the pool
    // go on using it.  A pool threads its free list through the memory it is not
    // lending out, so a freed record holds the pointer to the next free one; a checker
    // told to treat the block as unmapped would report the pool's own bookkeeping as
    // an invalid write, once per free.
    inline void MemcheckFree(void *mem, u64 size);
}


using algo::Attr;
using algo::Bool;
using algo::BumpToPow2;
using algo::Charset;
using algo::DCeiling;
using algo::DryrunQ;
using algo::EchoQ;
using algo::Errcode;
using algo::FailokQ;
using algo::FatalErrorExit;
using algo::Fildes;
using algo::Fill;
using algo::FindStr;
using algo::GetWeekdayName;
using algo::GetaryFcn;
using algo::Geti64Fcn;
using algo::IOEvtFlags;
using algo::InitFcn;
using algo::LineBuf;
using algo::Line_curs;
using algo::LspaceStr4;
using algo::MSECS_PER_DAY;
using algo::MaybeDirSep;
using algo::MaybeSpace;
using algo::Pathcomp;
using algo::SECS_PER_DAY;
using algo::SECS_PER_HOUR;
using algo::SECS_PER_MIN;
using algo::SetnumFcn;
using algo::SsimFname;
using algo::StringDesc;
using algo::SysCmd;
using algo::TimeStruct;
using algo::Tuple;
using algo::URL;
using algo::Word_curs;
using algo::aParseNum16;
using algo::aParseNum4;
using algo::aParseNum8;
using algo::cstring;
using algo::double_WeakRandom;
using algo::eol;
using algo::i32_WeakRandom;
using algo::strptr_Hash;
using algo::tempstr;

#include "include/gen/report_gen.h"
#include "include/gen/llp_gen.h"
#include "include/gen/ietf_gen.h"
#include "include/win32.h" // windows compatibility api

// INLINE FILE SECTION

#include "include/gen/_gen.inl.h"
#include "include/algo.inl.h"
#include "include/gen/report_gen.inl.h"
#include "include/gen/llp_gen.inl.h"
#include "include/gen/ietf_gen.inl.h"
#include "include/gen/algo_gen.inl.h"
#include "include/gen/algo_lib_gen.inl.h"

// presently cannot be avoided
#include "include/lib_json.h"

// Gcache pragma to precompile this header
void __gcache_pragma_pch_preprocess();
