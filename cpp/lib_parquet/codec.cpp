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
// Source: cpp/lib_parquet/codec.cpp
//
// The codec of a file compresses the body of each page.  A row of serdedb.pqcodec names
// each codec that lib_parquet reads and writes, keyed by its value in the footer, and the
// codec of lib_gzip (serdedb.codec) that does the work.
// - CompressPage compresses a page body, and appends it to the page.
// - InflatePage inflates a page body, which must have the size that the page header
//   gives.  The reader refuses a page that inflates to more than kMaxPageBytes, and
//   ReadChunk charges each page to the budget of the file before it inflates the page.
// - A codec with no row (LZO, BROTLI) has no Parquet form here: FileOpen and the
//   reader refuse it and name it.

#include "include/algo.h"
#include "include/lib_parquet.h"
#include "include/lib_gzip.h"

// Largest page a reader inflates: a damaged header names no more than this.
static const i64 kMaxPageBytes = i64(1) << 30;

// Compress page body BODY by the codec of FILE, and append it to OUT, which may hold the
// uncompressed levels of a v2 page.  FileOpen took only a codec with a row.  A body past
// the codec's input limit throws lib_gzip.compress_error (lib_gzip::Compress).
void lib_parquet::CompressPage(lib_parquet::FFile &file, algo::memptr body, algo::ByteAry &out) {
    lib_parquet::FPqcodec *codec = lib_parquet::ind_pqcodec_id_Find(file.opt.codec.value);
    vrfy(codec, tempstr() << "lib_parquet.bad_codec  codec:" << file.opt.codec.value);
    algo::cstring packed;
    lib_gzip::Compress(lib_gzip::ind_codec_FindX(codec->codec), body, file.opt.level, packed);
    ary_Addary(out, algo::strptr_ToMemptr(packed));
}

// Inflate the page body SRC, USIZE bytes inflated, by codec CODEC into OUT, and return
// whether it inflated to exactly USIZE bytes.  A codec with no row inflates nothing.
bool lib_parquet::InflatePage(i32 codec, algo::memptr src, i64 usize, algo::ByteAry &out) {
    lib_parquet::FPqcodec *row = lib_parquet::ind_pqcodec_id_Find(codec);
    algo::cstring page;
    bool capped = false;
    // max_out 0 means no bound to lib_gzip, so an empty page allows one byte, and fails on
    // the size
    bool ok = row && usize >= 0 && usize <= kMaxPageBytes;
    ok = ok && lib_gzip::Inflate(lib_gzip::ind_codec_FindX(row->codec), src, i64_Max(usize, 1), page, capped);
    ok = ok && ch_N(page) == usize;
    ary_RemoveAll(out);
    ary_Addary(out, algo::strptr_ToMemptr(page));
    return ok;
}
