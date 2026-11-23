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
// Target: lib_gzip (lib) -- Gzip compression wrapper (zlib)
// Exceptions: yes
// Source: cpp/lib_gzip/lib_gzip.cpp
//
// Wraps zlib in gzip-container mode (RFC 1952): Gzip and Gunzip convert a whole buffer,
// and GzipBegin/GzipWrite/GzipEnd compress a stream arriving in pieces into one gzip file.

#include "include/algo.h"
#include "include/lib_gzip.h"
#include <zlib.h>

// Gzip-compress SRC into DST (single call, no streaming).
void lib_gzip::Gzip(algo::strptr src, tempstr &dst) {
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    int rc = deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY);
    vrfy(rc == Z_OK, tempstr() << "lib_gzip.init_failed  rc:" << rc);
    uLong bound = deflateBound(&zs, uLong(ch_N(src)));
    i64 base_n = ch_N(dst);
    ch_Reserve(dst, i64(bound));
    zs.next_in = (Bytef*)src.elems;
    zs.avail_in = uInt(ch_N(src));
    zs.next_out = (Bytef*)(dst.ch_elems + base_n);
    zs.avail_out = uInt(bound);
    rc = deflate(&zs, Z_FINISH);
    vrfy(rc == Z_STREAM_END, tempstr() << "lib_gzip.deflate_failed  rc:" << rc);
    dst.ch_n = u64(base_n) + zs.total_out;
    deflateEnd(&zs);
}

// Inflate gzip buffer SRC into DST, growing DST in chunks until the stream's logical end.
// A nonzero MAX_OUT caps the output and inflation past it throws, because a tiny input can
// inflate to gigabytes.
void lib_gzip::Gunzip(algo::strptr src, algo::cstring &dst, i64 max_out DFLTVAL(0)) {
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    int rc = inflateInit2(&zs, 15 + 16);
    vrfy(rc == Z_OK, tempstr() << "lib_gzip.inflate_init_failed  rc:" << rc);
    zs.next_in = (Bytef*)src.elems;
    zs.avail_in = uInt(ch_N(src));
    i64 chunk = i64_Max(ch_N(src) * 4, 4096);
    bool too_large = false;
    do {
        i64 have_n = ch_N(dst);
        ch_Reserve(dst, chunk);
        zs.next_out = (Bytef*)(dst.ch_elems + have_n);
        zs.avail_out = uInt(chunk);
        rc = inflate(&zs, Z_NO_FLUSH);
        dst.ch_n = u64(have_n) + (chunk - zs.avail_out);
        too_large = max_out > 0 && i64(ch_N(dst)) > max_out;
    } while (rc == Z_OK && !too_large);
    inflateEnd(&zs);
    vrfy(rc == Z_STREAM_END || too_large, tempstr() << "lib_gzip.inflate_failed  rc:" << rc);
    vrfy(!too_large, tempstr() << "lib_gzip.inflate_too_large" << Keyval("max_out", max_out));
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
