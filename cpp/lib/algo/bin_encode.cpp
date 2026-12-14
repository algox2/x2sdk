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
// Source: cpp/lib/algo/bin_encode.cpp
//

#include "include/algo.h"
#include <cmath>

// VALUE as N bytes, a big-endian two's complement integer, the sign extended above the
// low sixteen bytes; SignedByteWidth gives the fewest bytes that hold it.
void algo::EncodeBEIntN(algo::ByteAry &buf, i128 value, i64 n) {
    for (i64 i = n - 1; i >= 0; i--) {
        ary_Alloc(buf) = u8(i >= 16 ? (value < 0 ? 0xff : 0) : u128(value) >> (8 * i));
    }
}

// Return the fewest bytes, 1 to 16, that hold VALUE as a two's complement integer.
i64 algo::SignedByteWidth(i128 value) {
    i64 n = 1;
    while (n < 16 && (value >> (8 * n - 1)) != 0 && (value >> (8 * n - 1)) != -1) {
        n++;
    }
    return n;
}

// -----------------------------------------------------------------------------

void algo::EncodeBoolean(algo::ByteAry &buf, bool value) {
    ary_Alloc(buf) = value;
}

void algo::EncodeU8(algo::ByteAry &buf, u8 value) {
    ary_Alloc(buf) = value;
}

void algo::EncodeI8(algo::ByteAry &buf, i8 value) {
    ary_Alloc(buf) = value;
}

void algo::EncodeBEU16(algo::ByteAry &buf, u16 value) {
    *(u16*)ary_AllocN(buf,sizeof value).elems = htobe16(value);
}

void algo::EncodeBEI16(algo::ByteAry &buf, i16 value) {
    EncodeBEU16(buf,value);
}

void algo::EncodeBEU32(algo::ByteAry &buf, u32 value) {
    *(u32*)ary_AllocN(buf,sizeof value).elems = htobe32(value);
}

void algo::EncodeBEI32(algo::ByteAry &buf, i32 value) {
    EncodeBEU32(buf,value);
}

void algo::EncodeBEU64(algo::ByteAry &buf, u64 value) {
    *(u64*)ary_AllocN(buf,sizeof value).elems = htobe64(value);
}

void algo::EncodeBEI64(algo::ByteAry &buf, i64 value) {
    EncodeBEU64(buf,value);
}

void algo::EncodeLEU32(algo::ByteAry &buf, u32 value) {
    *(u32*)ary_AllocN(buf,sizeof value).elems = htole32(value);
}

void algo::EncodeLEI32(algo::ByteAry &buf, i32 value) {
    EncodeLEU32(buf,value);
}

void algo::EncodeLEU64(algo::ByteAry &buf, u64 value) {
    *(u64*)ary_AllocN(buf,sizeof value).elems = htole64(value);
}

void algo::EncodeLEI64(algo::ByteAry &buf, i64 value) {
    EncodeLEU64(buf,value);
}

// -----------------------------------------------------------------------------

void algo::EncodeBEF64(algo::ByteAry &buf, double value) {
#if defined(__STDC_IEC_559__) || defined(__APPLE__)
    char *ptr = (char*)&value;
    EncodeBEU64(buf,*(u64*)ptr);
#else
#error "Unconformant float representation format"
#endif
}

void algo::EncodeLEF32(algo::ByteAry &buf, float value) {
#if defined(__STDC_IEC_559__) || defined(__APPLE__)
    u32 tmp;
    memcpy(&tmp,&value,sizeof tmp);
    EncodeLEU32(buf,tmp);
#else
#error "Unconformant float representation format"
#endif
}

// Append to BUF the IEEE 754 half (float16) nearest to VALUE, little-endian, a tie to
// the even half: sign, 5 bits of exponent, 10 of fraction.  A value at or past 65520,
// where the halves end, becomes an infinity; NaN becomes a quiet NaN.
void algo::EncodeLEF16(algo::ByteAry &buf, double value) {
    u16 sign = std::signbit(value) ? 0x8000 : 0;
    double mag = std::fabs(value);
    u16 bits = 0;
    if (std::isnan(value)) {
        bits = 0x7e00;
    } else if (mag >= 65520.0) {
        bits = 0x7c00;
    } else if (mag < std::ldexp(1.0, -14)) {
        // a subnormal counts units of 2^-24; one that rounds up to 0x400 is the least normal
        bits = u16(std::nearbyint(std::ldexp(mag, 24)));
    } else {
        int exp = 0;
        double frac = std::nearbyint(std::ldexp(std::frexp(mag, &exp), 11));
        exp += 14;
        if (frac == 2048) {
            frac = 1024;
            exp++;
        }
        bits = u16((exp << 10) | (int(frac) - 1024));
    }
    bits |= sign;
    ary_Alloc(buf) = u8(bits & 0xff);
    ary_Alloc(buf) = u8(bits >> 8);
}

void algo::EncodeLEF64(algo::ByteAry &buf, double value) {
#if defined(__STDC_IEC_559__) || defined(__APPLE__)
    u64 tmp;
    memcpy(&tmp,&value,sizeof tmp);
    EncodeLEU64(buf,tmp);
#else
#error "Unconformant float representation format"
#endif
}

// -----------------------------------------------------------------------------

// variable-length, continuation bit, u32
void algo::EncodeVLCLEU32(algo::ByteAry &buf, u32 value) {
    algo::EncodeVLCLEU64(buf,value);
}

// variable-length, continuation bit, i32, zigzag
void algo::EncodeVLCLEI32Z(algo::ByteAry &buf, i32 value) {
    EncodeVLCLEI64Z(buf,value);
}

// variable-length, continuation bit, u64
void algo::EncodeVLCLEU64(algo::ByteAry &buf, u64 value) {
    if (value) {
        int n_bits = algo::u64_BitScanReverse(value) + 1;
        int n_bytes = (n_bits + 6) / 7;
        algo::memptr bytes = ary_AllocN(buf,n_bytes);
        frep_(i,n_bytes) {
            bytes[i] = (value & 0x7f) | 0x80;
            value = value >> 7;
        }
        bytes[n_bytes-1] &= 0x7f;
    } else {
        ary_AllocN(buf,1).elems[0] = 0;
    }
}

// variable-length, continuation bit, i64, zigzag
void algo::EncodeVLCLEI64Z(algo::ByteAry &buf, i64 value) {
    u64 tmp = (value << 1) ^ (value >> 63);
    EncodeVLCLEU64(buf,tmp);
}

// -----------------------------------------------------------------------------

// UUID - raw bytes
void algo::EncodeUuid(algo::ByteAry &buf, algo::Uuid &value) {
    algo::memptr tmp((u8*)&value,sizeof value);
    ary_Addary(buf,tmp);
}
