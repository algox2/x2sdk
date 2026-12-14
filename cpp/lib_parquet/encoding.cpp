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
// Source: cpp/lib_parquet/encoding.cpp -- The decoders of page values
//
// An encoding turns the values of one data page into PLAIN values, which the physical
// type then reads (pqtype_<pqtype>_get).  A row of serdedb.pqencoding names each
// encoding that lib_parquet reads, keyed by its value in the page header.
// - Each decoder appends the NVAL present values of the page to the output of its
//   context: the column's values, or its dictionary for a dictionary page.  A boolean
//   becomes one byte, a BYTE_ARRAY a u32 length and the bytes.
// - The output grows by at most the context's limit, the bytes left to the file: a
//   dictionary index or a shared prefix repeats bytes, so a few stored bytes can name
//   gigabytes.
// - A decoder checks the width of a value, never the physical type: an encoding of a
//   width the type lacks refuses, and one the spec gives no form for at that width (a
//   DELTA_BINARY_PACKED FLOAT) decodes as the bytes of that width.

#include "include/algo.h"
#include "include/lib_parquet.h"

// Take N bytes from the limit of CTX, and return whether they were there; past it
// ctx.bound and no ctx.ok.
static bool Room(lib_parquet::Decodectx &ctx, i64 n) {
    bool ok = n >= 0 && n <= ctx.limit;
    if (ok) {
        ctx.limit -= n;
    } else {
        ctx.bound = true;
        ctx.ok = false;
    }
    return ok;
}

// Return N bytes appended to the output of CTX, or an empty range with ctx.ok false when
// N passes the limit of CTX.
static algo::aryptr<u8> OutAlloc(lib_parquet::Decodectx &ctx, i64 n) {
    algo::aryptr<u8> ret;
    ctx.ok = ctx.ok && Room(ctx, n);
    if (ctx.ok) {
        ret = ary_AllocN(*ctx.p_out, n);
    }
    return ret;
}

// Append BYTES to the output of CTX, after a u32 length when WITHLEN.
static void OutBytes(lib_parquet::Decodectx &ctx, algo::memptr bytes, bool withlen) {
    i64 n = i64(bytes.n_elems);
    algo::aryptr<u8> dst = OutAlloc(ctx, n + (withlen ? 4 : 0));
    if (ctx.ok && withlen) {
        u32 len = u32(n);
        memcpy(dst.elems, &len, 4);
        memcpy(dst.elems + 4, bytes.elems, n);
    } else if (ctx.ok) {
        memcpy(dst.elems, bytes.elems, n);
    }
}

// Whether the column of CTX holds booleans.
static bool BitsQ(lib_parquet::Decodectx &ctx) {
    return ctx.p_col->p_ptype && ctx.p_col->p_ptype->bits;
}

// Decode one DELTA_BINARY_PACKED run of COUNT values at the front of BUF onto VALS, eight
// bytes each, the arithmetic modulo 2^64, and advance BUF past the miniblocks that hold
// them.  The header's count must be COUNT.  The last block lists the bit width of each of
// its miniblocks, but holds only the miniblocks that hold a value.
static bool DeltaDecode(algo::memptr &buf, i64 count, algo::ByteAry &vals) {
    u64 blocksize = 0;
    u64 nmini = 0;
    u64 total = 0;
    i64 first = 0;
    bool ok = algo::DecodeVLCLEU64(buf, blocksize);
    ok = ok && algo::DecodeVLCLEU64(buf, nmini);
    ok = ok && algo::DecodeVLCLEU64(buf, total);
    ok = ok && algo::DecodeVLCLEI64Z(buf, first);
    ok = ok && blocksize > 0 && blocksize % 128 == 0 && nmini > 0 && blocksize % nmini == 0;
    u64 per = ok ? blocksize / nmini : 0;
    // a miniblock past INT32_MAX values would wrap the byte count of its bits
    ok = ok && per % 32 == 0 && per <= u64(INT32_MAX) && total == u64(count);
    u64 last = u64(first);
    if (ok && count > 0) {
        memcpy(ary_AllocN(vals, 8).elems, &last, 8);
    }
    i64 got = count > 0 ? 1 : 0;
    while (ok && got < count) {
        i64 mindelta = 0;
        ok = algo::DecodeVLCLEI64Z(buf, mindelta) && u64(buf.n_elems) >= nmini;
        algo::memptr widths = ok ? algo::memptr(buf.elems, nmini) : algo::memptr();
        buf = ok ? algo::RestFrom(buf, nmini) : algo::memptr();
        for (u64 m = 0; ok && m < nmini && got < count; m++) {
            int width = widths.elems[m];
            u64 nbyte = per * u64(width) / 8;
            ok = width <= 64 && u64(buf.n_elems) >= nbyte;
            for (u64 j = 0; ok && j < per && got < count; j++) {
                last += u64(mindelta) + lib_parquet::GetBits(buf.elems, j * u64(width), width);
                memcpy(ary_AllocN(vals, 8).elems, &last, 8);
                got++;
            }
            buf = ok ? algo::RestFrom(buf, i64(nbyte)) : algo::memptr();
        }
    }
    return ok;
}

// Return value I of VALS, which DeltaDecode wrote.
static u64 DeltaAt(algo::ByteAry &vals, i64 i) {
    u64 ret = 0;
    memcpy(&ret, vals.ary_elems + i * 8, 8);
    return ret;
}

// Each value in full: a boolean as a bit, a BYTE_ARRAY as a u32 length and the bytes,
// any other type as its fixed bytes.
void lib_parquet::pqencoding_PLAIN_decode(lib_parquet::Decodectx &ctx) {
    ctx.ok = ctx.nval >= 0;
    if (BitsQ(ctx)) {
        ctx.ok = ctx.ok && (ctx.nval + 7) / 8 <= i64(ctx.src.n_elems);
        algo::aryptr<u8> dst = OutAlloc(ctx, ctx.nval);
        for (i64 i = 0; ctx.ok && i < ctx.nval; i++) {
            dst.elems[i] = (ctx.src.elems[i / 8] >> (i % 8)) & 1;
        }
    } else if (ctx.width > 0) {
        ctx.ok = ctx.ok && ctx.nval <= i64(ctx.src.n_elems) / ctx.width;
        OutBytes(ctx, algo::memptr(ctx.src.elems, ctx.ok ? ctx.nval * ctx.width : 0), false);
    } else {
        algo::memptr buf = ctx.src;
        for (i64 i = 0; ctx.ok && i < ctx.nval; i++) {
            u32 n = 0;
            algo::memptr bytes;
            ctx.ok = algo::DecodeLEU32(buf, n);
            ctx.ok = ctx.ok && algo::DecodeNBytes(buf, n, bytes);
        }
        OutBytes(ctx, algo::memptr(ctx.src.elems, ctx.src.n_elems - buf.n_elems), false);
    }
}

// Booleans as RLE / bit-packed runs of width 1, after a u32 length.
void lib_parquet::pqencoding_RLE_decode(lib_parquet::Decodectx &ctx) {
    u32 len = 0;
    algo::memptr buf = ctx.src;
    ctx.ok = BitsQ(ctx);
    ctx.ok = ctx.ok && algo::DecodeLEU32(buf, len);
    ctx.ok = ctx.ok && len <= buf.n_elems;
    ctx.ok = ctx.ok && Room(ctx, ctx.nval);
    algo::memptr runs(buf.elems, ctx.ok ? len : 0);
    ctx.ok = ctx.ok && lib_parquet::HybridDecode(runs, 1, ctx.nval, 1, 1, *ctx.p_out);
}

// Indices into the dictionary page: a byte with their bit width, then RLE / bit-packed
// runs.  Each index appends its dictionary entry.
void lib_parquet::pqencoding_RLE_DICTIONARY_decode(lib_parquet::Decodectx &ctx) {
    lib_parquet::Col &col = *ctx.p_col;
    i64 ndict = dictoff_N(col);
    algo::memptr buf = ctx.src;
    ctx.ok = col.hasdict && buf.n_elems >= 1 && ctx.nval >= 0 && (ndict > 0 || ctx.nval == 0);
    int width = ctx.ok ? buf.elems[0] : 0;
    algo::ByteAry idx;
    if (ctx.ok) {
        buf = algo::RestFrom(buf, 1);
        ctx.ok = lib_parquet::HybridDecode(buf, width, ctx.nval, u32(ndict > 0 ? ndict - 1 : 0), 4, idx);
    }
    for (i64 i = 0; ctx.ok && i < ctx.nval; i++) {
        u32 k = 0;
        memcpy(&k, idx.ary_elems + i * 4, 4);
        i64 beg = dictoff_qFind(col, k);
        i64 end = i64(k) + 1 < ndict ? dictoff_qFind(col, k + 1) : ary_N(col.dict);
        OutBytes(ctx, algo::memptr(col.dict.ary_elems + beg, end - beg), false);
    }
}

// The deprecated name of RLE_DICTIONARY in a data page.
void lib_parquet::pqencoding_PLAIN_DICTIONARY_decode(lib_parquet::Decodectx &ctx) {
    lib_parquet::pqencoding_RLE_DICTIONARY_decode(ctx);
}

// INT32 and INT64 as bit-packed differences from the value before.
void lib_parquet::pqencoding_DELTA_BINARY_PACKED_decode(lib_parquet::Decodectx &ctx) {
    algo::ByteAry vals;
    algo::memptr buf = ctx.src;
    ctx.ok = !BitsQ(ctx) && (ctx.width == 4 || ctx.width == 8) && ctx.nval >= 0;
    ctx.ok = ctx.ok && DeltaDecode(buf, ctx.nval, vals);
    algo::aryptr<u8> dst = OutAlloc(ctx, ctx.ok ? ctx.nval * ctx.width : 0);
    for (i64 i = 0; ctx.ok && i < ctx.nval; i++) {
        u64 v = DeltaAt(vals, i);
        // little-endian: the low four bytes are the INT32
        memcpy(dst.elems + i * ctx.width, &v, ctx.width);
    }
}

// The lengths as DELTA_BINARY_PACKED, then the bytes of every value, one after the other.
void lib_parquet::pqencoding_DELTA_LENGTH_BYTE_ARRAY_decode(lib_parquet::Decodectx &ctx) {
    algo::ByteAry lens;
    algo::memptr buf = ctx.src;
    ctx.ok = !BitsQ(ctx) && ctx.width == 0 && ctx.nval >= 0;
    ctx.ok = ctx.ok && DeltaDecode(buf, ctx.nval, lens);
    for (i64 i = 0; ctx.ok && i < ctx.nval; i++) {
        i64 n = i64(DeltaAt(lens, i));
        algo::memptr bytes;
        ctx.ok = n >= 0 && n <= INT32_MAX;
        ctx.ok = ctx.ok && algo::DecodeNBytes(buf, n, bytes);
        OutBytes(ctx, bytes, true);
    }
}

// The length of the prefix each value shares with the value before, and the suffix that
// follows it (DELTA_LENGTH_BYTE_ARRAY), for BYTE_ARRAY and FIXED_LEN_BYTE_ARRAY.
void lib_parquet::pqencoding_DELTA_BYTE_ARRAY_decode(lib_parquet::Decodectx &ctx) {
    algo::ByteAry prefix;
    algo::ByteAry lens;
    algo::ByteAry prev;
    algo::ByteAry cur;
    algo::memptr buf = ctx.src;
    ctx.ok = !BitsQ(ctx) && ctx.nval >= 0;
    ctx.ok = ctx.ok && DeltaDecode(buf, ctx.nval, prefix);
    ctx.ok = ctx.ok && DeltaDecode(buf, ctx.nval, lens);
    for (i64 i = 0; ctx.ok && i < ctx.nval; i++) {
        i64 np = i64(DeltaAt(prefix, i));
        i64 ns = i64(DeltaAt(lens, i));
        algo::memptr suffix;
        ctx.ok = np >= 0 && np <= ary_N(prev) && ns >= 0 && ns <= INT32_MAX - np;
        ctx.ok = ctx.ok && algo::DecodeNBytes(buf, ns, suffix);
        ctx.ok = ctx.ok && (ctx.width == 0 || np + ns == ctx.width);
        if (ctx.ok) {
            ary_RemoveAll(cur);
            ary_Addary(cur, algo::memptr(prev.ary_elems, np));
            ary_Addary(cur, suffix);
            OutBytes(ctx, ary_Getary(cur), ctx.width == 0);
            algo::TSwap(prev, cur);
        }
    }
}

// Byte k of every value, then byte k+1: for a type of fixed width.
void lib_parquet::pqencoding_BYTE_STREAM_SPLIT_decode(lib_parquet::Decodectx &ctx) {
    i64 w = ctx.width;
    i64 n = ctx.nval;
    ctx.ok = !BitsQ(ctx) && w > 0 && n >= 0 && n <= i64(ctx.src.n_elems) / w;
    algo::aryptr<u8> dst = OutAlloc(ctx, ctx.ok ? n * w : 0);
    for (i64 i = 0; ctx.ok && i < n; i++) {
        for (i64 k = 0; k < w; k++) {
            dst.elems[i * w + k] = ctx.src.elems[k * n + i];
        }
    }
}
