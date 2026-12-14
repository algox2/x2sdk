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
// Source: cpp/lib_parquet/bloom.cpp -- The split-block bloom filter of the writer
//
// A column the caller names (Writeopt.bloom) gets a split-block bloom filter in each
// chunk, after its pages: a BloomFilterHeader, then the bitset.
// - The bitset is blocks of 32 bytes, eight u32 words each, a power of two bytes in all,
//   sized for the chunk's distinct values at the false positive rate of Writeopt.bloomfpp.
// - A value's hash is xxHash64, seed 0, of its PLAIN bytes (a BYTE_ARRAY with no
//   length).  The high 32 bits pick the block, and the low 32 bits set one bit in each
//   word, by the eight salts of the spec.

#include "include/algo.h"
#include "include/lib_parquet.h"
#include <math.h>

// Return the bytes of a bloom filter for NDV distinct values at false positive rate
// FPP: the bits the spec's formula gives, rounded up to a power of two from 32 bytes
// to 128 MiB.
i64 lib_parquet::BloomBytes(i64 ndv, double fpp) {
    double bits = -8.0 * double(i64_Max(ndv, 1)) / log(1.0 - pow(fpp, 1.0 / 8.0));
    i64 ret = 32;
    while (ret < (i64(1) << 27) && double(ret) * 8 < bits) {
        ret *= 2;
    }
    return ret;
}

// Return the bit that the value whose hash is HASH sets in word I of its block.
static u32 BloomBit(u64 hash, int i) {
    const u32 salt[8] = {0x47b6137bU, 0x44974d91U, 0x8824ad5bU, 0xa2b7289dU, 0x705495c7U, 0x2df1424bU, 0x9efc4947U, 0x5c6bfb31U};
    return u32(1) << ((u32(hash) * salt[i]) >> 27);
}

// Return the byte offset of word I of the block that the value whose hash is HASH picks
// in a bitset of NBYTE bytes.
static u64 BloomWordAt(i64 nbyte, u64 hash, int i) {
    u64 block = ((hash >> 32) * (u64(nbyte) / 32)) >> 32;
    return block * 32 + i * 4;
}

// Set in BITS, a bloom filter's bitset, the bits of the value whose hash is HASH.
void lib_parquet::BloomInsert(algo::ByteAry &bits, u64 hash) {
    for (int i = 0; i < 8; i++) {
        u32 word = 0;
        u8 *at = bits.ary_elems + BloomWordAt(ary_N(bits), hash, i);
        memcpy(&word, at, 4);
        word |= BloomBit(hash, i);
        memcpy(at, &word, 4);
    }
}

// Whether BITS, a bloom filter's bitset of whole blocks, may hold the value whose hash is
// HASH: every bit BloomInsert sets for it is set.  An empty bitset holds nothing.
bool lib_parquet::BloomHasQ(algo::memptr bits, u64 hash) {
    bool ret = bits.n_elems >= 32;
    for (int i = 0; ret && i < 8; i++) {
        u32 word = 0;
        memcpy(&word, bits.elems + BloomWordAt(bits.n_elems, hash, i), 4);
        ret = (word & BloomBit(hash, i)) != 0;
    }
    return ret;
}

// Write the bloom filter of the NVAL present values of COL onto OUT, sized for NDV
// distinct values, at the end of FILE, and point META at it.  An encrypted column stores
// the header and the bitset as modules (StoreModule).
void lib_parquet::WriteBloom(lib_parquet::FFile &file, lib_parquet::Col &col, i64 ndv, parquet::ColumnMetaData &meta, algo::cstring &out) {
    algo::ByteAry bits;
    (void)ary_AllocNVal(bits, lib_parquet::BloomBytes(ndv, file.opt.bloomfpp), u8(0));
    for (i64 i = 0; i < valoff_N(col); i++) {
        lib_parquet::BloomInsert(bits, algo::Xxh64(lib_parquet::ValueBody(file, col, i), 0));
    }
    parquet::BloomFilterHeader bh;
    bh.num_bytes = i32(ary_N(bits));
    parquet::block_SetPresent(bh.algorithm);
    parquet::xxhash_SetPresent(bh.hash);
    parquet::uncompressed_SetPresent(bh.compression);
    algo::ByteAry head;
    parquet::BloomFilterHeader_ThriftEncode(bh, head);
    lib_parquet::StoreModule(file, col, lib_parquet_Module_value_bloomhead, col.rg, 0, head);
    lib_parquet::StoreModule(file, col, lib_parquet_Module_value_bloombits, col.rg, 0, bits);
    parquet::bloom_filter_offset_Set(meta, file.offset);
    parquet::bloom_filter_length_Set(meta, i32(ary_N(head) + ary_N(bits)));
    lib_parquet::AppendBytes(out, head);
    lib_parquet::AppendBytes(out, bits);
    file.offset += ary_N(head) + ary_N(bits);
}
