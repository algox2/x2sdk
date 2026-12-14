// Copyright (C) 2024-2026 AlgoX2 Corp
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
// Target: algo_lib (lib) -- Support library for all executables
// Exceptions: NO
// Source: cpp/lib/algo/bin_decode.cpp
//

#include "include/algo.h"

// -----------------------------------------------------------------------------

// single byte
bool algo::DecodeU8(algo::memptr &buf, u8 &result) {
    result = 0;
    bool ok = elems_N(buf) >= 1;
    if (ok) {
        result = buf.elems[0];
        buf = RestFrom(buf,1);
    }
    return ok;
}

//------------------------------------------------------------------------------

// single byte, signed
bool algo::DecodeI8(algo::memptr &buf, i8 &result) {
    u8 tmp(0);
    bool ok = algo::DecodeU8(buf,tmp);
    result = tmp;
    return ok;
}

//------------------------------------------------------------------------------

// single byte, boolean
bool algo::DecodeBoolean(algo::memptr &buf, bool &result) {
    u8 tmp(0);
    bool ok = algo::DecodeU8(buf,tmp);
    result = tmp;
    return ok;
}

//------------------------------------------------------------------------------

// two-byte, big-endian
bool algo::DecodeBEU16(algo::memptr &buf, u16 &result) {
    constexpr int len = sizeof result;
    result = 0;
    bool ok = buf.n_elems >= len;
    if (ok) {
        result = be16toh(*(u16*)buf.elems);
        buf = RestFrom(buf,len);
    }
    return ok;
}

//------------------------------------------------------------------------------

// two-byte, big endian, signed
bool algo::DecodeBEI16(algo::memptr &buf, i16 &result) {
    u16 tmp;
    bool ok = algo::DecodeBEU16(buf,tmp);
    result = tmp;
    return ok;
}

//------------------------------------------------------------------------------

// four-byte, big-endian
bool algo::DecodeBEU32(algo::memptr &buf, u32 &result) {
    constexpr int len = sizeof result;
    result = 0;
    bool ok = buf.n_elems >= len;
    if (ok) {
        result = be32toh(*(u32*)buf.elems);
        buf = RestFrom(buf,len);
    }
    return ok;
}

//------------------------------------------------------------------------------

// four-byte, big-endian signed
bool algo::DecodeBEI32(algo::memptr &buf, i32 &result) {
    u32 tmp;
    bool ok = algo::DecodeBEU32(buf,tmp);
    result = tmp;
    return ok;
}

//------------------------------------------------------------------------------

// eight-byte, big-endian
bool algo::DecodeBEU64(algo::memptr &buf, u64 &result) {
    constexpr int len = sizeof result;
    result = 0;
    bool ok = buf.n_elems >= len;
    if (ok) {
        result = be64toh(*(u64*)buf.elems);
        buf = RestFrom(buf,len);
    }
    return ok;
}

//------------------------------------------------------------------------------

// eight-byte, big-endian signed
bool algo::DecodeBEI64(algo::memptr &buf, i64 &result) {
    u64 tmp;
    bool ok = algo::DecodeBEU64(buf,tmp);
    result = tmp;
    return ok;
}

// four-byte, little-endian
bool algo::DecodeLEU32(algo::memptr &buf, u32 &result) {
    constexpr int len = sizeof result;
    result = 0;
    bool ok = buf.n_elems >= len;
    if (ok) {
        result = le32toh(*(u32*)buf.elems);
        buf = RestFrom(buf,len);
    }
    return ok;
}

//------------------------------------------------------------------------------

// four-byte, little-endian signed
bool algo::DecodeLEI32(algo::memptr &buf, i32 &result) {
    u32 tmp;
    bool ok = algo::DecodeLEU32(buf,tmp);
    result = tmp;
    return ok;
}

//------------------------------------------------------------------------------

// eight-byte, little-endian
bool algo::DecodeLEU64(algo::memptr &buf, u64 &result) {
    constexpr int len = sizeof result;
    result = 0;
    bool ok = buf.n_elems >= len;
    if (ok) {
        result = le64toh(*(u64*)buf.elems);
        buf = RestFrom(buf,len);
    }
    return ok;
}

//------------------------------------------------------------------------------

// eight-byte, little-endian signed
bool algo::DecodeLEI64(algo::memptr &buf, i64 &result) {
    u64 tmp;
    bool ok = algo::DecodeLEU64(buf,tmp);
    result = tmp;
    return ok;
}

// -----------------------------------------------------------------------------

bool algo::DecodeBEF64(algo::memptr &buf, double &result) {
#if defined(__STDC_IEC_559__) || defined(__APPLE__)
    u64 tmp;
    bool ok = algo::DecodeBEU64(buf,tmp);
    char *ptr = (char*)&tmp;
    result = *(double*)ptr;
    return ok;
#else
#error "Unconformant float representation format"
#endif
}

// Decode an IEEE 754 half (float16), little-endian: sign, 5 bits of exponent, 10 of
// fraction.  RESULT is its value, which every double holds exactly.
bool algo::DecodeLEF16(algo::memptr &buf, double &result) {
    u8 lo = 0;
    u8 hi = 0;
    bool ok = algo::DecodeU8(buf, lo) && algo::DecodeU8(buf, hi);
    u16 bits = u16(lo | (hi << 8));
    int exp = (bits >> 10) & 0x1f;
    int frac = bits & 0x3ff;
    double mag = exp == 0x1f ? (frac ? NAN : INFINITY)
        : exp == 0 ? ldexp(double(frac), -24)
        : ldexp(double(frac | 0x400), exp - 25);
    result = (bits & 0x8000) ? -mag : mag;
    return ok;
}

bool algo::DecodeLEF32(algo::memptr &buf, float &result) {
#if defined(__STDC_IEC_559__) || defined(__APPLE__)
    u32 tmp;
    bool ok = algo::DecodeLEU32(buf,tmp);
    memcpy(&result,&tmp,sizeof result);
    return ok;
#else
#error "Unconformant float representation format"
#endif
}

bool algo::DecodeLEF64(algo::memptr &buf, double &result) {
#if defined(__STDC_IEC_559__) || defined(__APPLE__)
    u64 tmp;
    bool ok = algo::DecodeLEU64(buf,tmp);
    memcpy(&result,&tmp,sizeof result);
    return ok;
#else
#error "Unconformant float representation format"
#endif
}

// -----------------------------------------------------------------------------

// continuation bit (bit 7 of each byte), little-endian, u32.
// A value above 0xffffffff, a varint over five bytes or an unterminated one leaves BUF and RESULT alone.
// Pinned by atf_unit algo_lib.DecodeVLCLERange.
bool algo::DecodeVLCLEU32(algo::memptr &buf, u32 &result) {
    result = 0;
    u32 value(0);
    bool overflow(false);
    int pos(0);
    bool stop(false);
    int shift = 0;
    for (; !stop && !overflow && shift<32 && pos<elems_N(buf); ++pos) {
        u8 c = buf[pos];
        stop = ~c & 0x80;
        u32 bytes = c & 0x7f;
        value |= bytes << shift;
        overflow = bytes != (bytes << shift) >> shift;
        shift += 7;
    }
    bool ret = stop && !overflow;
    if (ret) {
        result = value;
        buf = RestFrom(buf,pos);
    }
    return ret;
}

//------------------------------------------------------------------------------

// continuation bit (bit 7 of each byte), little-endian, u32, signed zigzag
// sign - bit 0 (lsb)
// unsigned mantissa - bits 1..N (msb)
bool algo::DecodeVLCLEI32Z(algo::memptr &buf, i32 &result) {
    result = 0;
    u32 tmp;
    bool ok = DecodeVLCLEU32(buf,tmp);
    if (ok) {
        result = (tmp >> 1) ^ (-(tmp & 1));
    }
    return ok;
}

//------------------------------------------------------------------------------

// continuation bit (bit 7 of each byte), little-endian, u64.
// A value above 64 bits, a varint over ten bytes or an unterminated one leaves BUF and RESULT alone.
// Pinned by atf_unit algo_lib.DecodeVLCLERange.
bool algo::DecodeVLCLEU64(algo::memptr &buf, u64 &result) {
    result = 0;
    u64 value(0);
    bool overflow(false);
    int pos(0);
    bool stop(false);
    int shift = 0;
    for (; !stop && !overflow && shift<64 && pos<elems_N(buf); ++pos) {
        u8 c = buf[pos];
        stop = ~c & 0x80;
        u64 bytes = c & 0x7f;
        value |= bytes << shift;
        overflow = bytes != (bytes << shift) >> shift;
        shift += 7;
    }
    bool ret = stop && !overflow;
    if (ret) {
        result = value;
        buf = RestFrom(buf,pos);
    }
    return ret;
}

//------------------------------------------------------------------------------

// continuation - bit 7 (msb) of each byte, little-endian, signed zigzag:
// sign - bit 0 (lsb)
// unsigned mantissa - bits 1..N (msb)
bool algo::DecodeVLCLEI64Z(algo::memptr &buf, i64 &result) {
    result = 0;
    u64 tmp;
    bool ok = DecodeVLCLEU64(buf,tmp);
    if (ok) {
        result = (tmp >> 1) ^ (-(tmp & 1));
    }
    return ok;
}

// -----------------------------------------------------------------------------

// N bytes, raw.  N comes from the wire, so it is accepted only in [0,bytes remaining in BUF];
// anything else leaves BUF and RESULT alone.  N is signed 64-bit so no caller's length wraps in.
// Pinned by atf_unit algo_lib.DecodeNRange.
bool algo::DecodeNBytes(algo::memptr &buf, i64 n, algo::memptr &result) {
    result = algo::memptr();
    bool ok = n >= 0 && elems_N(buf) >= n;
    if (ok) {
        result = FirstN(buf,n);
        buf = RestFrom(buf,n);
    }
    return ok;
}

// N bytes, a big-endian two's complement integer of any width, as an Avro or Parquet
// decimal holds its unscaled value.  The bytes above the low sixteen may only extend the
// sign: a value wider than 128 bits, or an N outside [1,bytes remaining in BUF], leaves
// BUF and RESULT alone.
bool algo::DecodeBEIntN(algo::memptr &buf, i64 n, i128 &result) {
    algo::memptr rest = buf;
    algo::memptr bytes;
    bool ok = n >= 1 && algo::DecodeNBytes(rest, n, bytes);
    bool neg = ok && (bytes.elems[0] & 0x80) != 0;
    u128 acc = neg ? ~u128(0) : 0;
    for (i64 i = 0; ok && i < n; i++) {
        ok = i + 16 >= n || bytes.elems[i] == (neg ? 0xff : 0);
        acc = (acc << 8) | bytes.elems[i];
    }
    ok = ok && (n <= 16 || ((bytes.elems[n - 16] & 0x80) != 0) == neg);
    if (ok) {
        result = i128(acc);
        buf = rest;
    }
    return ok;
}

// -----------------------------------------------------------------------------

// N bytes as chars, accepting the same range of N as DecodeNBytes.
bool algo::DecodeNChars(algo::memptr &buf, i64 n, strptr &result) {
    result = strptr();
    bool ok = n >= 0 && elems_N(buf) >= n;
    if (ok) {
        result = ToStrPtr(FirstN(buf,n));
        buf = RestFrom(buf,n);
    }
    return ok;
}

////////////////////////////////////////////////////////////////////////////////

// zero-terminated string
bool algo::DecodeZeroterm(algo::strptr &buf, strptr &result) {
    result = strptr();
    int end = FindChar(buf,'\0');
    bool ok = end>=0;
    if (ok) {
        result = FirstN(buf,end);
        buf = RestFrom(buf,end+1);
    }
    return ok;
}

// zero-terminated string
bool algo::DecodeZeroterm(algo::memptr &buf, strptr &result) {
    strptr tmp = memptr_ToStrptr(buf);
    bool ok = DecodeZeroterm(tmp,result);
    buf = strptr_ToMemptr(tmp);
    return ok;
}

// -----------------------------------------------------------------------------

// UUID - raw bytes
bool algo::DecodeUuid(algo::memptr &buf, algo::Uuid &result) {
    constexpr int len = sizeof result;
    algo::memptr tmp;
    bool ok = DecodeNBytes(buf, len, tmp);
    if (ok) {
        memcpy(&result, tmp.elems, len);
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Begin one decode of a generated wire codec (PbufDecode, JsonDecode, ThriftDecode, a
// skip of a nested Thrift value): enter one nesting level, and at the outermost level
// reset the allocation count (WireDecodeAlloc).  Return false past 100 levels, the limit
// of protobuf: a recursive message (a value holding a list of values) is otherwise as deep
// as its input, and a hostile input of 2 bytes per level overflows the stack.  Every call
// is paired with WireDecodeEnd.
bool algo_lib::WireDecodeBegin() {
    if (_db.wire_depth == 0) {
        _db.wire_alloc = 0;
    }
    _db.wire_depth++;
    return _db.wire_depth <= 100;
}

// End the decode that WireDecodeBegin began.
void algo_lib::WireDecodeEnd() {
    _db.wire_depth--;
}

// Count N bytes of array capacity the decode reserved for a repeated element (0 when the
// array had room); return false once the outermost decode has reserved past
// wire_alloc_max.  An empty submessage takes 2 bytes of input and a record of 100 or more,
// so a decode is bounded by what it allocates.
bool algo_lib::WireDecodeAlloc(i64 n) {
    _db.wire_alloc += n;
    return _db.wire_alloc <= _db.wire_alloc_max;
}
