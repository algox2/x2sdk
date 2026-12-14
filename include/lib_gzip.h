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
// Header: include/lib_gzip.h
//

#include "include/gen/lib_gzip_gen.h"
#include "include/gen/lib_gzip_gen.inl.h"

namespace lib_gzip { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_gzip/lib_gzip.cpp
    //

    // The bytes as they are.
    //     (user-implemented function, prototype is in amc-generated header)
    // void codec_none_compress(lib_gzip::Codecctx &ctx); // serdedb.codec:none

    // The bytes as they are.
    // void codec_none_inflate(lib_gzip::Codecctx &ctx); // serdedb.codec:none

    // One gzip member at the level of CTX: 1 to 9, else zlib's default.
    // void codec_gzip_compress(lib_gzip::Codecctx &ctx); // serdedb.codec:gzip

    // One or more gzip members, one after the other.
    // void codec_gzip_inflate(lib_gzip::Codecctx &ctx); // serdedb.codec:gzip

    // One Zstandard frame at the level of CTX, 0 for zstd's default.
    // void codec_zstd_compress(lib_gzip::Codecctx &ctx); // serdedb.codec:zstd

    // One or more Zstandard frames, one after the other.
    // void codec_zstd_inflate(lib_gzip::Codecctx &ctx); // serdedb.codec:zstd

    // One LZ4 frame at the level of CTX, 0 for LZ4's default.
    // void codec_lz4_compress(lib_gzip::Codecctx &ctx); // serdedb.codec:lz4

    // One or more LZ4 frames, one after the other.
    // void codec_lz4_inflate(lib_gzip::Codecctx &ctx); // serdedb.codec:lz4

    // One raw LZ4 block.
    // void codec_lz4block_compress(lib_gzip::Codecctx &ctx); // serdedb.codec:lz4block

    // One raw LZ4 block.  The block does not state its inflated size, so max_out must give
    // it: the block inflates to at most max_out bytes.  An output past it fails as a damaged
    // block, since the two look alike.
    // void codec_lz4block_inflate(lib_gzip::Codecctx &ctx); // serdedb.codec:lz4block

    // One Hadoop LZ4 block: its inflated and stored sizes, each a big-endian u32, then the
    // raw LZ4 block.
    // void codec_lz4hadoop_compress(lib_gzip::Codecctx &ctx); // serdedb.codec:lz4hadoop

    // Hadoop LZ4 blocks, one after the other.  An old writer (parquet-cpp before 1.5) wrote
    // one raw LZ4 block under this codec, so bytes that do not parse as Hadoop blocks read
    // as a raw block (lz4block), as Arrow reads them.  A block size past max_out is such a
    // failure; it caps the output only when the raw block fails too.
    // void codec_lz4hadoop_inflate(lib_gzip::Codecctx &ctx); // serdedb.codec:lz4hadoop

    // One raw Snappy block.
    // void codec_snappy_compress(lib_gzip::Codecctx &ctx); // serdedb.codec:snappy

    // One raw Snappy block, which states its inflated size first.
    // void codec_snappy_inflate(lib_gzip::Codecctx &ctx); // serdedb.codec:snappy

    // Compress SRC by CODEC at LEVEL, 0 for the codec's default, appending the result to OUT.
    // A failure of the codec's library, or SRC past the codec's input limit, throws
    // lib_gzip.compress_error.
    void Compress(lib_gzip::FCodec &codec, algo::memptr src, int level, algo::cstring &out);

    // Inflate SRC by CODEC, appending the result to OUT, and return whether the bytes
    // inflated and ended where the codec's data ends.  A nonzero MAX_OUT bounds how far OUT
    // grows; an output past it sets CAPPED and fails.  A failure leaves OUT as it was.
    bool Inflate(lib_gzip::FCodec &codec, algo::memptr src, i64 max_out, algo::cstring &out, bool &capped);

    // Gzip-compress SRC, appending it to DST, at zlib's default level.
    void Gzip(algo::strptr src, algo::cstring &dst);

    // Inflate SRC, one or more gzip members, appending it to DST.  Bytes that are no gzip
    // throw lib_gzip.inflate_failed.  A nonzero MAX_OUT bounds how far DST grows, and an
    // output past it throws lib_gzip.inflate_too_large.
    void Gunzip(algo::strptr src, algo::cstring &dst, i64 max_out = 0);

    // Open GZIP as an empty gzip stream at LEVEL, 1 (cheapest) to 9, or -1 for zlib's default 6.
    void GzipBegin(lib_gzip::FGzip &gzip, int level = -1);

    // Compress SRC into the open stream GZIP, appending whatever comes out to DST.
    void GzipWrite(lib_gzip::FGzip &gzip, algo::strptr src, algo::cstring &dst);

    // Release GZIP's compressor without finishing the stream, for a producer abandoning output.
    void GzipAbort(lib_gzip::FGzip &gzip);

    // Close stream GZIP, appending its tail to DST; the tail plus all GzipWrite output is one gzip file.
    void GzipEnd(lib_gzip::FGzip &gzip, algo::cstring &dst);
}
