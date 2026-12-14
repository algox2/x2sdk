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
// Target: lib_gzip (lib) -- Compress and inflate bytes in each codec of serdedb.codec: gzip, Zstandard, LZ4, Snappy
// Exceptions: yes
// Source: cpp/lib_gzip/lib_gzip.cpp
//
// A row of serdedb.codec names each codec, one wire form of compressed bytes, and its two
// hooks do the work (codec_<codec>_compress, codec_<codec>_inflate).
// - Compress appends the compressed bytes to its output.  A failure of the codec's library
//   fails it, and so does a source past the codec's input limit: 4 GiB for gzip, about
//   2 GiB (LZ4_MAX_INPUT_SIZE) for a raw LZ4 block and Hadoop LZ4.
// - Inflate appends the inflated bytes to its output.  The bytes must end where the
//   codec's data ends: bytes after the last gzip member, Zstandard frame or LZ4 frame
//   fail.  A nonzero max_out bounds how far the output grows, since a few bytes can
//   inflate to gigabytes; an output past it sets capped.  A failure leaves the output as
//   it was.
// - A framing that one protocol adds (Kafka's xerial Snappy, a Parquet page's exact
//   size) stays with that protocol's library.
// - Gzip and Gunzip are the gzip codec on a whole buffer, and GzipBegin, GzipWrite and
//   GzipEnd compress a stream arriving in pieces into one gzip file.

#include "include/algo.h"
#include "include/lib_gzip.h"
#include <zlib.h>
#include <zstd.h>
#include <lz4.h>
#include <lz4frame.h>
#include <snappy-c.h>

// Bytes a streaming codec writes per call.
static const i64 kChunk = 65536;

// Return room after the output of CTX for a codec to write up to CHUNK bytes into, cut
// to one byte past max_out, so that an output past max_out shows in Grow.  BASE is the
// size of the output before the codec ran.
static algo::aryptr<u8> Room(lib_gzip::Codecctx &ctx, i64 base, i64 chunk) {
    algo::cstring &out = *ctx.p_out;
    i64 n = ctx.max_out > 0 ? i64_Min(chunk, base + ctx.max_out + 1 - ch_N(out)) : chunk;
    ch_Reserve(out, n);
    return algo::aryptr<u8>((u8*)out.ch_elems + ch_N(out), n);
}

// Add to the output of CTX the N bytes a codec wrote into its room (Room).  An output
// past max_out sets capped and clears ok.
static void Grow(lib_gzip::Codecctx &ctx, i64 base, i64 n) {
    ctx.p_out->ch_n += u64(n);
    if (ctx.max_out > 0 && ch_N(*ctx.p_out) - base > ctx.max_out) {
        ctx.capped = true;
        ctx.ok = false;
    }
}

// Return room for exactly N more bytes after the output of CTX.
static char *Reserve(lib_gzip::Codecctx &ctx, i64 n) {
    ch_Reserve(*ctx.p_out, n);
    return ctx.p_out->ch_elems + ch_N(*ctx.p_out);
}

// The bytes as they are.
void lib_gzip::codec_none_compress(lib_gzip::Codecctx &ctx) {
    *ctx.p_out << algo::memptr_ToStrptr(ctx.src);
    ctx.ok = true;
}

// The bytes as they are.
void lib_gzip::codec_none_inflate(lib_gzip::Codecctx &ctx) {
    i64 base = ch_N(*ctx.p_out);
    algo::aryptr<u8> dst = Room(ctx, base, ctx.src.n_elems);
    i64 n = i64_Min(dst.n_elems, ctx.src.n_elems);
    memcpy(dst.elems, ctx.src.elems, n);
    ctx.ok = true;
    Grow(ctx, base, n);
}

// One gzip member at the level of CTX: 1 to 9, else zlib's default.
void lib_gzip::codec_gzip_compress(lib_gzip::Codecctx &ctx) {
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    int level = ctx.level >= 1 && ctx.level <= 9 ? ctx.level : Z_DEFAULT_COMPRESSION;
    ctx.ok = ctx.src.n_elems <= UINT32_MAX && deflateInit2(&zs, level, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) == Z_OK;
    i64 cap = ctx.ok ? i64(deflateBound(&zs, uLong(ctx.src.n_elems))) : 0;
    zs.next_in = ctx.src.elems;
    zs.avail_in = uInt(ctx.src.n_elems);
    zs.next_out = (Bytef*)Reserve(ctx, cap);
    zs.avail_out = uInt(cap);
    ctx.ok = ctx.ok && deflate(&zs, Z_FINISH) == Z_STREAM_END;
    ctx.p_out->ch_n += ctx.ok ? zs.total_out : 0;
    deflateEnd(&zs);
}

// One or more gzip members, one after the other.
void lib_gzip::codec_gzip_inflate(lib_gzip::Codecctx &ctx) {
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    i64 base = ch_N(*ctx.p_out);
    ctx.ok = ctx.src.n_elems <= UINT32_MAX && inflateInit2(&zs, 15 + 16) == Z_OK;
    zs.next_in = ctx.src.elems;
    zs.avail_in = uInt(ctx.src.n_elems);
    int rc = Z_OK;
    while (ctx.ok && (rc != Z_STREAM_END || zs.avail_in > 0)) {
        if (rc == Z_STREAM_END) {
            // another member follows
            ctx.ok = inflateReset(&zs) == Z_OK;
        }
        algo::aryptr<u8> dst = Room(ctx, base, kChunk);
        zs.next_out = dst.elems;
        zs.avail_out = uInt(dst.n_elems);
        rc = ctx.ok ? inflate(&zs, Z_NO_FLUSH) : Z_DATA_ERROR;
        ctx.ok = rc == Z_OK || rc == Z_STREAM_END;
        Grow(ctx, base, dst.n_elems - i64(zs.avail_out));
    }
    inflateEnd(&zs);
}

// One Zstandard frame at the level of CTX, 0 for zstd's default.
void lib_gzip::codec_zstd_compress(lib_gzip::Codecctx &ctx) {
    size_t cap = ZSTD_compressBound(ctx.src.n_elems);
    char *dst = Reserve(ctx, i64(cap));
    size_t n = ZSTD_compress(dst, cap, ctx.src.elems, ctx.src.n_elems, ctx.level);
    ctx.ok = !ZSTD_isError(n);
    ctx.p_out->ch_n += ctx.ok ? n : 0;
}

// One or more Zstandard frames, one after the other.
void lib_gzip::codec_zstd_inflate(lib_gzip::Codecctx &ctx) {
    i64 base = ch_N(*ctx.p_out);
    ZSTD_DCtx *dctx = ZSTD_createDCtx();
    ZSTD_inBuffer src = {ctx.src.elems, size_t(ctx.src.n_elems), 0};
    size_t hint = 1;
    ctx.ok = dctx != NULL;
    // hint 0: a frame ended
    while (ctx.ok && (hint != 0 || src.pos < src.size)) {
        size_t before = src.pos;
        algo::aryptr<u8> dst = Room(ctx, base, kChunk);
        ZSTD_outBuffer to = {dst.elems, size_t(dst.n_elems), 0};
        hint = ZSTD_decompressStream(dctx, &to, &src);
        ctx.ok = !ZSTD_isError(hint) && (to.pos > 0 || src.pos > before);
        Grow(ctx, base, i64(to.pos));
    }
    ZSTD_freeDCtx(dctx);
}

// One LZ4 frame at the level of CTX, 0 for LZ4's default.
void lib_gzip::codec_lz4_compress(lib_gzip::Codecctx &ctx) {
    LZ4F_preferences_t prefs;
    memset(&prefs, 0, sizeof(prefs));
    prefs.compressionLevel = ctx.level;
    size_t cap = LZ4F_compressFrameBound(ctx.src.n_elems, &prefs);
    char *dst = Reserve(ctx, i64(cap));
    size_t n = LZ4F_compressFrame(dst, cap, ctx.src.elems, ctx.src.n_elems, &prefs);
    ctx.ok = !LZ4F_isError(n);
    ctx.p_out->ch_n += ctx.ok ? n : 0;
}

// One or more LZ4 frames, one after the other.
void lib_gzip::codec_lz4_inflate(lib_gzip::Codecctx &ctx) {
    i64 base = ch_N(*ctx.p_out);
    LZ4F_dctx *dctx = NULL;
    ctx.ok = !LZ4F_isError(LZ4F_createDecompressionContext(&dctx, LZ4F_VERSION));
    size_t at = 0;
    size_t hint = 1;
    // hint 0: a frame ended
    while (ctx.ok && (hint != 0 || at < size_t(ctx.src.n_elems))) {
        algo::aryptr<u8> dst = Room(ctx, base, kChunk);
        size_t nout = size_t(dst.n_elems);
        size_t nin = size_t(ctx.src.n_elems) - at;
        hint = LZ4F_decompress(dctx, dst.elems, &nout, ctx.src.elems + at, &nin, NULL);
        ctx.ok = !LZ4F_isError(hint) && (nout > 0 || nin > 0);
        at += ctx.ok ? nin : 0;
        Grow(ctx, base, ctx.ok ? i64(nout) : 0);
    }
    LZ4F_freeDecompressionContext(dctx);
}

// One raw LZ4 block.
void lib_gzip::codec_lz4block_compress(lib_gzip::Codecctx &ctx) {
    ctx.ok = ctx.src.n_elems <= LZ4_MAX_INPUT_SIZE;
    int cap = ctx.ok ? LZ4_compressBound(int(ctx.src.n_elems)) : 0;
    char *dst = Reserve(ctx, cap);
    int n = ctx.ok ? LZ4_compress_default((const char*)ctx.src.elems, dst, int(ctx.src.n_elems), cap) : 0;
    ctx.ok = n > 0;
    ctx.p_out->ch_n += ctx.ok ? n : 0;
}

// One raw LZ4 block.  The block does not state its inflated size, so max_out must give
// it: the block inflates to at most max_out bytes.  An output past it fails as a damaged
// block, since the two look alike.
void lib_gzip::codec_lz4block_inflate(lib_gzip::Codecctx &ctx) {
    ctx.ok = ctx.max_out > 0 && ctx.max_out <= LZ4_MAX_INPUT_SIZE && ctx.src.n_elems <= LZ4_MAX_INPUT_SIZE;
    char *dst = Reserve(ctx, ctx.ok ? ctx.max_out : 0);
    int n = ctx.ok ? LZ4_decompress_safe((const char*)ctx.src.elems, dst, int(ctx.src.n_elems), int(ctx.max_out)) : -1;
    ctx.ok = n >= 0;
    ctx.p_out->ch_n += ctx.ok ? n : 0;
}

// One Hadoop LZ4 block: its inflated and stored sizes, each a big-endian u32, then the
// raw LZ4 block.
void lib_gzip::codec_lz4hadoop_compress(lib_gzip::Codecctx &ctx) {
    ctx.ok = ctx.src.n_elems <= LZ4_MAX_INPUT_SIZE;
    int cap = ctx.ok ? LZ4_compressBound(int(ctx.src.n_elems)) : 0;
    char *dst = Reserve(ctx, i64(cap) + 8);
    int n = ctx.ok ? LZ4_compress_default((const char*)ctx.src.elems, dst + 8, int(ctx.src.n_elems), cap) : 0;
    ctx.ok = n > 0;
    u32 usize = htobe32(u32(ctx.src.n_elems));
    u32 csize = htobe32(u32(n));
    memcpy(dst, &usize, 4);
    memcpy(dst + 4, &csize, 4);
    ctx.p_out->ch_n += ctx.ok ? n + 8 : 0;
}

// Hadoop LZ4 blocks, one after the other.  An old writer (parquet-cpp before 1.5) wrote
// one raw LZ4 block under this codec, so bytes that do not parse as Hadoop blocks read
// as a raw block (lz4block), as Arrow reads them.  A block size past max_out is such a
// failure; it caps the output only when the raw block fails too.
void lib_gzip::codec_lz4hadoop_inflate(lib_gzip::Codecctx &ctx) {
    i64 base = ch_N(*ctx.p_out);
    algo::memptr src = ctx.src;
    bool over = false;
    ctx.ok = true;
    while (ctx.ok && src.n_elems > 0) {
        u32 usize = 0;
        u32 csize = 0;
        ctx.ok = algo::DecodeBEU32(src, usize) && algo::DecodeBEU32(src, csize);
        ctx.ok = ctx.ok && i64(csize) <= i64(src.n_elems) && usize <= LZ4_MAX_INPUT_SIZE;
        over = ctx.ok && ctx.max_out > 0 && ch_N(*ctx.p_out) - base + i64(usize) > ctx.max_out;
        ctx.ok = ctx.ok && !over;
        char *dst = Reserve(ctx, ctx.ok ? usize : 0);
        int n = ctx.ok ? LZ4_decompress_safe((const char*)src.elems, dst, int(csize), int(usize)) : -1;
        ctx.ok = n == int(usize);
        ctx.p_out->ch_n += ctx.ok ? n : 0;
        src = ctx.ok ? algo::RestFrom(src, csize) : algo::memptr();
    }
    if (!ctx.ok) {
        ctx.p_out->ch_n = base;
        lib_gzip::codec_lz4block_inflate(ctx);
        ctx.capped = !ctx.ok && over;
    }
}

// One raw Snappy block.
void lib_gzip::codec_snappy_compress(lib_gzip::Codecctx &ctx) {
    size_t n = snappy_max_compressed_length(ctx.src.n_elems);
    char *dst = Reserve(ctx, i64(n));
    ctx.ok = snappy_compress((const char*)ctx.src.elems, ctx.src.n_elems, dst, &n) == SNAPPY_OK;
    ctx.p_out->ch_n += ctx.ok ? n : 0;
}

// One raw Snappy block, which states its inflated size first.
void lib_gzip::codec_snappy_inflate(lib_gzip::Codecctx &ctx) {
    size_t n = 0;
    ctx.ok = snappy_uncompressed_length((const char*)ctx.src.elems, ctx.src.n_elems, &n) == SNAPPY_OK;
    ctx.capped = ctx.ok && ctx.max_out > 0 && i64(n) > ctx.max_out;
    ctx.ok = ctx.ok && !ctx.capped;
    char *dst = Reserve(ctx, ctx.ok ? i64(n) : 0);
    ctx.ok = ctx.ok && snappy_uncompress((const char*)ctx.src.elems, ctx.src.n_elems, dst, &n) == SNAPPY_OK;
    ctx.p_out->ch_n += ctx.ok ? n : 0;
}

// Compress SRC by CODEC at LEVEL, 0 for the codec's default, appending the result to OUT.
// A failure of the codec's library, or SRC past the codec's input limit, throws
// lib_gzip.compress_error.
void lib_gzip::Compress(lib_gzip::FCodec &codec, algo::memptr src, int level, algo::cstring &out) {
    lib_gzip::Codecctx ctx;
    ctx.src = src;
    ctx.level = level;
    ctx.p_out = &out;
    lib_gzip::compress_Call(codec, ctx);
    vrfy(ctx.ok, tempstr() << "lib_gzip.compress_error" << Keyval("codec", codec.codec) << Keyval("bytes", src.n_elems));
}

// Inflate SRC by CODEC, appending the result to OUT, and return whether the bytes
// inflated and ended where the codec's data ends.  A nonzero MAX_OUT bounds how far OUT
// grows; an output past it sets CAPPED and fails.  A failure leaves OUT as it was.
bool lib_gzip::Inflate(lib_gzip::FCodec &codec, algo::memptr src, i64 max_out, algo::cstring &out, bool &capped) {
    i64 base = ch_N(out);
    lib_gzip::Codecctx ctx;
    ctx.src = src;
    ctx.max_out = max_out;
    ctx.p_out = &out;
    lib_gzip::inflate_Call(codec, ctx);
    capped = ctx.capped;
    if (!ctx.ok) {
        out.ch_n = u64(base);
    }
    return ctx.ok;
}

// Gzip-compress SRC, appending it to DST, at zlib's default level.
void lib_gzip::Gzip(algo::strptr src, algo::cstring &dst) {
    lib_gzip::Compress(lib_gzip::ind_codec_FindX("gzip"), algo::strptr_ToMemptr(src), 0, dst);
}

// Inflate SRC, one or more gzip members, appending it to DST.  Bytes that are no gzip
// throw lib_gzip.inflate_failed.  A nonzero MAX_OUT bounds how far DST grows, and an
// output past it throws lib_gzip.inflate_too_large.
void lib_gzip::Gunzip(algo::strptr src, algo::cstring &dst, i64 max_out DFLTVAL(0)) {
    bool capped = false;
    bool ok = lib_gzip::Inflate(lib_gzip::ind_codec_FindX("gzip"), algo::strptr_ToMemptr(src), max_out, dst, capped);
    vrfy(ok || capped, "lib_gzip.inflate_failed");
    vrfy(!capped, tempstr() << "lib_gzip.inflate_too_large" << Keyval("max_out", max_out));
}

// -----------------------------------------------------------------------------
// Open GZIP as an empty gzip stream at LEVEL, 1 (cheapest) to 9, or -1 for zlib's default 6.
void lib_gzip::GzipBegin(lib_gzip::FGzip &gzip, int level DFLTVAL(-1)) {
    vrfy(gzip.zs == 0, "lib_gzip.already_open");
    z_stream *zs = (z_stream*)malloc(sizeof(z_stream));
    vrfy(zs, "lib_gzip.out_of_memory");
    memset(zs, 0, sizeof(*zs));
    int rc = deflateInit2(zs, level, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY);
    vrfy(rc == Z_OK, tempstr() << "lib_gzip.init_failed  rc:" << rc);
    gzip.zs = (u64)(uintptr_t)zs;
}

// -----------------------------------------------------------------------------
// Drive stream GZIP until zlib has taken all of SRC, appending its output to DST.  zlib
// decides when bytes leave, so a call may append nothing.
static void GzipDrive(lib_gzip::FGzip &gzip, int flush, algo::cstring &dst) {
    z_stream *zs = (z_stream*)(uintptr_t)gzip.zs;
    bool done = false;
    while (!done) {
        i64 have_n = ch_N(dst);
        i64 chunk = 65536;
        ch_Reserve(dst, chunk);
        zs->next_out = (Bytef*)(dst.ch_elems + have_n);
        zs->avail_out = uInt(chunk);
        int rc = deflate(zs, flush);
        vrfy(rc == Z_OK || rc == Z_BUF_ERROR || rc == Z_STREAM_END, tempstr() << "lib_gzip.deflate_failed  rc:" << rc);
        dst.ch_n = u64(have_n) + (chunk - zs->avail_out);
        done = zs->avail_in == 0 && zs->avail_out > 0;
    }
}

// -----------------------------------------------------------------------------
// Compress SRC into the open stream GZIP, appending whatever comes out to DST.
void lib_gzip::GzipWrite(lib_gzip::FGzip &gzip, algo::strptr src, algo::cstring &dst) {
    z_stream *zs = (z_stream*)(uintptr_t)gzip.zs;
    vrfy(zs, "lib_gzip.not_open");
    zs->next_in = (Bytef*)src.elems;
    zs->avail_in = uInt(ch_N(src));
    GzipDrive(gzip, Z_NO_FLUSH, dst);
}

// -----------------------------------------------------------------------------
// Release GZIP's compressor without finishing the stream, for a producer abandoning output.
void lib_gzip::GzipAbort(lib_gzip::FGzip &gzip) {
    z_stream *zs = (z_stream*)(uintptr_t)gzip.zs;
    if (zs) {
        deflateEnd(zs);
        free(zs);
        gzip.zs = 0;
    }
}

// -----------------------------------------------------------------------------
// Close stream GZIP, appending its tail to DST; the tail plus all GzipWrite output is one gzip file.
void lib_gzip::GzipEnd(lib_gzip::FGzip &gzip, algo::cstring &dst) {
    z_stream *zs = (z_stream*)(uintptr_t)gzip.zs;
    vrfy(zs, "lib_gzip.not_open");
    zs->next_in = NULL;
    zs->avail_in = 0;
    GzipDrive(gzip, Z_FINISH, dst);
    deflateEnd(zs);
    free(zs);
    gzip.zs = 0;
}
