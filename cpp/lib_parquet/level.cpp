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
// Target: lib_parquet (lib) -- Writes Avro bodies to a Parquet file. Reads a Parquet file as JSON rows
// Exceptions: yes
// Source: cpp/lib_parquet/level.cpp
//
// The repetition and definition levels of a page use the RLE / bit-packed hybrid.
// HybridEncode writes a run of one value as an RLE run, and other values as groups of 8
// bit-packed values, for levels (RleEncode) and dictionary indices.  HybridDecode reads
// both forms, for levels (RleDecode) and for the values of a page (dictionary indices,
// RLE booleans).  BitPackedDecode reads the levels of the deprecated BIT_PACKED encoding.

#include "include/algo.h"
#include "include/lib_parquet.h"

// Bits that hold a level up to MAX.
int lib_parquet::BitWidth(int max) {
    return max > 0 ? int(algo::u32_BitScanReverse(u32(max))) + 1 : 0;
}

// Return value I of VALS, little-endian integers of NBYTE bytes (1 or 4).
static u32 IntAt(algo::memptr vals, int nbyte, i64 i) {
    u32 ret = 0;
    memcpy(&ret, vals.elems + i * nbyte, nbyte);
    return ret;
}

// Length of the run of equal values at I in VALS, N values of NBYTE bytes, counted up
// to LIMIT.
static i64 RunLen(algo::memptr vals, int nbyte, i64 n, i64 i, i64 limit) {
    i64 j = i;
    u32 v = IntAt(vals, nbyte, i);
    while (j < n && j - i < limit && IntAt(vals, nbyte, j) == v) {
        j++;
    }
    return j - i;
}

// Append to OUT one bit-packed group: the eight values of VALS from I, each WIDTH bits,
// the first in the lowest bits.  A value past the N values packs as 0.
static void PutPackedGroup(algo::memptr vals, int nbyte, i64 n, i64 i, int width, algo::ByteAry &out) {
    algo::aryptr<u8> dst = ary_AllocN(out, width);
    memset(dst.elems, 0, width);
    for (int k = 0; k < 8 && i + k < n; k++) {
        u32 v = IntAt(vals, nbyte, i + k);
        for (int b = 0; b < width; b++) {
            int bit = k * width + b;
            dst.elems[bit >> 3] |= u8(((v >> b) & 1) << (bit & 7));
        }
    }
}

// Encode VALS, little-endian integers of NBYTE bytes (1 or 4), each WIDTH bits (1 to
// 32), onto OUT in the hybrid encoding: a run of eight or more equal values as one RLE
// run, the rest as bit-packed groups of eight.  Only the last group is padded past the
// values' end, where a reader stops at its count.
void lib_parquet::HybridEncode(algo::memptr vals, int nbyte, int width, algo::ByteAry &out) {
    i64 n = i64(vals.n_elems) / nbyte;
    i64 i = 0;
    int vbyte = (width + 7) / 8;
    while (i < n) {
        i64 run = RunLen(vals, nbyte, n, i, INT64_MAX);
        if (run >= 8) {
            u32 v = IntAt(vals, nbyte, i);
            algo::EncodeVLCLEU64(out, u64(run) << 1);
            for (int b = 0; b < vbyte; b++) {
                ary_Alloc(out) = u8(v >> (8 * b));
            }
            i += run;
        } else {
            // at most 63 groups make a one-byte header, written once the count is known
            i64 head = ary_N(out);
            ary_Alloc(out) = 0;
            int ngroup = 0;
            while (i < n && ngroup < 63 && RunLen(vals, nbyte, n, i, 8) < 8) {
                PutPackedGroup(vals, nbyte, n, i, width, out);
                i += 8;
                ngroup++;
            }
            out.ary_elems[head] = u8((ngroup << 1) | 1);
        }
    }
}

// Encode the levels LEV, each WIDTH bits, onto OUT in the hybrid encoding (HybridEncode).
void lib_parquet::RleEncode(algo::memptr lev, int width, algo::ByteAry &out) {
    lib_parquet::HybridEncode(lev, 1, width, out);
}

// Return the WIDTH bits of P from bit BITOFF, lowest bit first (Parquet's bit packing).
// WIDTH is at most 64.
u64 lib_parquet::GetBits(const u8 *p, u64 bitoff, int width) {
    u64 ret = 0;
    int got = 0;
    while (got < width) {
        u64 at = bitoff + u64(got);
        int shift = int(at & 7);
        int take = i32_Min(8 - shift, width - got);
        ret |= u64((p[at >> 3] >> shift) & ((1u << take) - 1)) << got;
        got += take;
    }
    return ret;
}

// Append V to OUT as a little-endian integer of NBYTE bytes, 1 or 4.
static void PutValue(algo::ByteAry &out, u32 v, int nbyte) {
    if (nbyte == 1) {
        ary_Alloc(out) = u8(v);
    } else {
        memcpy(ary_AllocN(out, 4).elems, &v, 4);
    }
}

// Decode COUNT values of WIDTH bits, 0 to 32, from the RLE / bit-packed hybrid at the
// front of BUF onto OUT, each a little-endian integer of NBYTE bytes (1 or 4), and
// advance BUF past the runs read.  A value above MAX breaks the page.  The last
// bit-packed group pads past COUNT, and an RLE run may pass it; the decode stops at COUNT.
bool lib_parquet::HybridDecode(algo::memptr &buf, int width, i64 count, u32 max, int nbyte, algo::ByteAry &out) {
    bool ok = width >= 0 && width <= 32 && count >= 0;
    int vbyte = (width + 7) / 8;
    i64 left = count;
    while (ok && left > 0) {
        u64 head = 0;
        ok = algo::DecodeVLCLEU64(buf, head);
        if (ok && (head & 1)) {
            u64 ngroup = head >> 1;
            // a division: ngroup * width wraps for a damaged header
            ok = ngroup > 0 && (width == 0 || ngroup <= u64(buf.n_elems) / u64(width));
            i64 nv = ngroup >= (u64(left) + 7) / 8 ? left : i64(ngroup) * 8;
            for (i64 k = 0; ok && k < nv; k++) {
                u64 v = lib_parquet::GetBits(buf.elems, u64(k) * u64(width), width);
                ok = v <= max;
                PutValue(out, u32(v), nbyte);
            }
            if (ok) {
                buf = algo::RestFrom(buf, i64(ngroup) * width);
                left -= nv;
            }
        } else if (ok) {
            u64 run = head >> 1;
            ok = run > 0 && i64(buf.n_elems) >= vbyte;
            u64 v = 0;
            for (int b = 0; ok && b < vbyte; b++) {
                v |= u64(buf.elems[b]) << (8 * b);
            }
            ok = ok && v <= max;
            if (ok) {
                i64 n = run < u64(left) ? i64(run) : left;
                buf = algo::RestFrom(buf, vbyte);
                if (nbyte == 1) {
                    (void)ary_AllocNVal(out, n, u8(v));
                } else {
                    for (i64 k = 0; k < n; k++) {
                        PutValue(out, u32(v), nbyte);
                    }
                }
                left -= n;
            }
        }
    }
    return ok;
}

// Decode COUNT levels of WIDTH bits from the hybrid encoding in BUF onto LEV.  A level
// above MAX breaks the page.
bool lib_parquet::RleDecode(algo::memptr buf, int width, i64 count, int max, algo::ByteAry &lev) {
    return width > 0 && width <= 8 && lib_parquet::HybridDecode(buf, width, count, u32(max), 1, lev);
}

// Decode COUNT levels of WIDTH bits from the deprecated BIT_PACKED encoding at the front
// of BUF onto LEV, and advance BUF past them.  The levels pack from the highest bit of
// each byte, with no header and no length.  A level above MAX breaks the page.
bool lib_parquet::BitPackedDecode(algo::memptr &buf, int width, i64 count, int max, algo::ByteAry &lev) {
    bool ok = width > 0 && width <= 8 && count >= 0 && count <= i64(buf.n_elems) * 8 / width;
    i64 nbyte = ok ? (count * width + 7) / 8 : 0;
    for (i64 i = 0; ok && i < count; i++) {
        int v = 0;
        for (int b = 0; b < width; b++) {
            i64 at = i * width + b;
            v = (v << 1) | ((buf.elems[at >> 3] >> (7 - (at & 7))) & 1);
        }
        ok = v <= max;
        ary_Alloc(lev) = u8(v);
    }
    if (ok) {
        buf = algo::RestFrom(buf, nbyte);
    }
    return ok;
}
