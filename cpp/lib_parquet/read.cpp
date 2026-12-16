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
// Source: cpp/lib_parquet/read.cpp
//
// The reader.
// - ReadFooterAt reads the footer.  OpenSchema (schema.cpp) finds the Avro schema of
//   its rows and maps it to nodes.
// - ReadChunk decodes the pages of each column chunk into the levels and values of its
//   column: a dictionary page, then data pages of version 1 or 2.  The encoding of the
//   values (encoding.cpp) turns them into PLAIN values, and the codec (codec.cpp)
//   inflates the page.
// - Assemble uses the levels to rebuild each row as the events a walk of its Avro body
//   sends (lib_avro::SendEvent), so lib_avro's printer prints it.  The physical type of
//   a column reads each value (pqtype_<pqtype>_get).
// - Each page takes its size from the byte limit of the caller.
// - The main functions (main.cpp) call these: ReadJson and GetKv.

#include "include/algo.h"
#include "include/lib_avro.h"
#include "include/lib_parquet.h"

// Return the value of KEY in the footer's key-value metadata META, or NULL.
algo::cstring *lib_parquet::KvFind(parquet::FileMetaData &meta, algo::strptr key) {
    algo::cstring *ret = NULL;
    ind_beg(parquet::FileMetaData_key_value_metadata_curs, kv, meta) if (!ret && kv.key == key) {
        ret = &kv.value;
    }ind_end;
    return ret;
}

// Set the error of RD, unless it has one, to REASON after the column (ColPath) and row
// group.
static void ChunkErr(lib_parquet::Chunkrd &rd, algo::strptr reason) {
    algo::SetIfEmpty(rd.err, tempstr() << "column " << lib_parquet::ColPath(*rd.p_col) << " of row group " << rd.rg << ": " << reason);
}

// Set the error of RD: the chunk inflates past the bytes left to the file.
static void BoundErr(lib_parquet::Chunkrd &rd) {
    ChunkErr(rd, "inflates past the bound the reader holds a file to");
}

// Take COST bytes from the bytes left to the file, and return whether they were there.
static bool Spend(lib_parquet::Chunkrd &rd, i64 cost) {
    bool ok = cost >= 0 && cost <= rd.budget;
    if (ok) {
        rd.budget -= cost;
    } else {
        BoundErr(rd);
    }
    return ok;
}

// Decode the NVAL present values in SRC, encoded by ENC, onto OUT
// (pqencoding_<pqencoding>_decode), taking the bytes they add from the bytes left to the
// file.  The scratch the decoder holds while it runs (serdedb.pqencoding.scratch per
// value) is taken too, and given back after.  An encoding with no row of
// serdedb.pqencoding refuses.
static bool DecodeValues(lib_parquet::Chunkrd &rd, i32 enc, algo::memptr src, i64 nval, algo::ByteAry &out) {
    lib_parquet::FPqencoding *row = lib_parquet::ind_pqencoding_id_Find(enc);
    lib_parquet::Decodectx ctx;
    ctx.p_col = rd.p_col;
    ctx.p_out = &out;
    ctx.src = src;
    ctx.nval = nval;
    ctx.width = rd.width;
    i64 scratch = row && nval >= 0 && nval <= INT32_MAX ? row->scratch * nval : 0;
    ctx.limit = rd.budget - scratch;
    ctx.ok = row != NULL;
    if (!row) {
        ChunkErr(rd, tempstr() << "encoding " << enc << " has no row of serdedb.pqencoding; lib_parquet does not read it");
    } else if (ctx.limit < 0) {
        BoundErr(rd);
    } else {
        lib_parquet::decode_Call(*row, ctx);
        rd.budget = ctx.limit + scratch;
        if (ctx.bound) {
            BoundErr(rd);
        } else if (!ctx.ok) {
            ChunkErr(rd, tempstr() << "the " << row->pqencoding << " values of a page do not decode");
        }
    }
    return ctx.ok;
}

// Inflate SRC, the compressed part of a page, to exactly USIZE bytes into OUT.
static bool Inflate(lib_parquet::Chunkrd &rd, algo::memptr src, i64 usize, algo::ByteAry &out) {
    bool ok = lib_parquet::InflatePage(rd.p_codec->id, src, usize, out);
    if (!ok) {
        ChunkErr(rd, tempstr() << "a " << rd.p_codec->pqcodec << " page does not inflate to the size its header gives");
    }
    return ok;
}

// Decode the NLEV levels up to MAX in the LEN bytes at the front of BUF onto LEV, RLE /
// bit-packed with no length in front, and advance BUF past them.  A column with no levels
// of this kind stores none, and each level is 0.
static bool ReadLevels(lib_parquet::Chunkrd &rd, algo::memptr &buf, int max, i64 len, i64 nlev, algo::ByteAry &lev) {
    bool ok = len >= 0 && len <= i64(buf.n_elems);
    if (ok && max == 0) {
        (void)ary_AllocNVal(lev, nlev, u8(0));
    } else if (ok) {
        ok = lib_parquet::RleDecode(algo::memptr(buf.elems, len), lib_parquet::BitWidth(max), nlev, max, lev);
    }
    buf = ok ? algo::RestFrom(buf, len) : algo::memptr();
    if (!ok) {
        ChunkErr(rd, "the levels of a page do not decode");
    }
    return ok;
}

// Decode NLEV levels up to MAX at the front of BUF onto LEV, in encoding ENC of a v1
// page, and advance BUF past them: RLE after a u32 length (ReadLevels), or the
// deprecated BIT_PACKED.
static bool ReadLevelsV1(lib_parquet::Chunkrd &rd, algo::memptr &buf, int max, i32 enc, i64 nlev, algo::ByteAry &lev) {
    u32 len = 0;
    bool ok = max == 0 || enc == parquet_Encoding_value_RLE || enc == parquet_Encoding_value_BIT_PACKED;
    if (!ok) {
        ChunkErr(rd, tempstr() << "levels of encoding " << enc << "; levels are RLE or BIT_PACKED");
    } else if (max == 0) {
        ok = ReadLevels(rd, buf, max, 0, nlev, lev);
    } else if (enc == parquet_Encoding_value_RLE) {
        ok = algo::DecodeLEU32(buf, len) && ReadLevels(rd, buf, max, len, nlev, lev);
    } else {
        ok = lib_parquet::BitPackedDecode(buf, lib_parquet::BitWidth(max), nlev, max, lev);
    }
    if (!ok) {
        ChunkErr(rd, "the levels of a page do not decode");
    }
    return ok;
}

// Return how many of the last NLEV entries of COL are present values.
static i64 CountPresent(lib_parquet::Col &col, i64 nlev) {
    i64 ret = 0;
    for (i64 i = ary_N(col.def) - nlev; i < ary_N(col.def); i++) {
        ret += col.def.ary_elems[i] == col.maxdef;
    }
    return ret;
}

// Check the entry count NLEV of a data page against the entries left to the chunk, and
// take its cost: the inflated size USIZE, and the two levels of each entry.
static bool PageStart(lib_parquet::Chunkrd &rd, i64 nlev, i64 usize) {
    bool ok = nlev >= 0 && nlev <= rd.left && usize >= 0;
    if (ok) {
        rd.left -= nlev;
        ok = Spend(rd, usize + 2 * nlev);
    } else {
        ChunkErr(rd, "a page's entry count or size does not fit the chunk");
    }
    return ok;
}

// Fill Col.dictoff of the column of RD with the start of each of the NENT entries of
// its dictionary.
static bool IndexDict(lib_parquet::Chunkrd &rd, i64 nent) {
    lib_parquet::Col &col = *rd.p_col;
    algo::memptr buf = ary_Getary(col.dict);
    bool ok = true;
    for (i64 i = 0; ok && i < nent; i++) {
        dictoff_Alloc(col) = ary_N(col.dict) - i64(buf.n_elems);
        u32 n = rd.width;
        algo::memptr bytes;
        if (rd.width == 0) {
            ok = algo::DecodeLEU32(buf, n);
        }
        ok = ok && algo::DecodeNBytes(buf, n, bytes);
    }
    return ok;
}

// A dictionary page: its values, PLAIN, become the column's dictionary, and the start of
// each entry goes to Col.dictoff.  It comes before every data page of the chunk.
static bool ReadDictPage(lib_parquet::Chunkrd &rd, parquet::PageHeader &ph, algo::memptr body) {
    lib_parquet::Col &col = *rd.p_col;
    parquet::DictionaryPageHeader &dh = ph.dictionary_page_header;
    i32 enc = dh.encoding.value;
    bool ok = parquet::dictionary_page_header_PresentQ(ph) && !col.hasdict && ary_N(col.def) == 0 && dh.num_values >= 0;
    algo::ByteAry page;
    if (!ok) {
        ChunkErr(rd, "a dictionary page with no header, a second one, or one after a data page");
    } else if (enc != parquet_Encoding_value_PLAIN && enc != parquet_Encoding_value_PLAIN_DICTIONARY) {
        ok = false;
        ChunkErr(rd, tempstr() << "a dictionary page of encoding " << enc << "; a dictionary page is PLAIN");
    } else {
        ok = Spend(rd, ph.uncompressed_page_size);
        ok = ok && Inflate(rd, body, ph.uncompressed_page_size, page);
        // a dictionary page holds PLAIN values, whatever name its header gives them
        ok = ok && DecodeValues(rd, parquet_Encoding_value_PLAIN, ary_Getary(page), dh.num_values, col.dict);
        ok = ok && IndexDict(rd, dh.num_values);
        col.hasdict = ok;
    }
    return ok;
}

// A data page of version 1: the whole page is compressed, the repetition levels and the
// definition levels follow one another, then the values.
static bool ReadPageV1(lib_parquet::Chunkrd &rd, parquet::PageHeader &ph, algo::memptr body) {
    lib_parquet::Col &col = *rd.p_col;
    parquet::DataPageHeader &dh = ph.data_page_header;
    i64 nlev = dh.num_values;
    algo::ByteAry page;
    bool ok = parquet::data_page_header_PresentQ(ph);
    if (!ok) {
        ChunkErr(rd, "a data page with no header");
    }
    ok = ok && PageStart(rd, nlev, ph.uncompressed_page_size);
    ok = ok && Inflate(rd, body, ph.uncompressed_page_size, page);
    algo::memptr buf = ary_Getary(page);
    ok = ok && ReadLevelsV1(rd, buf, col.maxrep, dh.repetition_level_encoding.value, nlev, col.rep);
    ok = ok && ReadLevelsV1(rd, buf, col.maxdef, dh.definition_level_encoding.value, nlev, col.def);
    ok = ok && DecodeValues(rd, dh.encoding.value, buf, CountPresent(col, nlev), col.val);
    return ok;
}

// A data page of version 2: the repetition levels and the definition levels come first,
// never compressed and with their lengths in the header; the codec compresses the values
// alone, unless the header says they are not compressed.
static bool ReadPageV2(lib_parquet::Chunkrd &rd, parquet::PageHeader &ph, algo::memptr body) {
    lib_parquet::Col &col = *rd.p_col;
    parquet::DataPageHeaderV2 &dh = ph.data_page_header_v2;
    i64 nlev = dh.num_values;
    i64 usize = i64(ph.uncompressed_page_size) - dh.repetition_levels_byte_length - dh.definition_levels_byte_length;
    algo::ByteAry page;
    bool ok = parquet::data_page_header_v2_PresentQ(ph) && usize >= 0;
    if (!ok) {
        ChunkErr(rd, "a v2 data page with no header, or whose levels pass its size");
    }
    ok = ok && PageStart(rd, nlev, ph.uncompressed_page_size);
    ok = ok && ReadLevels(rd, body, col.maxrep, dh.repetition_levels_byte_length, nlev, col.rep);
    ok = ok && ReadLevels(rd, body, col.maxdef, dh.definition_levels_byte_length, nlev, col.def);
    if (ok && dh.is_compressed) {
        ok = Inflate(rd, body, usize, page);
    } else if (ok) {
        ary_Addary(page, body);
    }
    ok = ok && DecodeValues(rd, dh.encoding.value, ary_Getary(page), CountPresent(col, nlev), col.val);
    return ok;
}

// Read the page of header PH and bytes BODY, opened if encrypted, into the column of RD,
// by its type.  An index page holds nothing the reader needs.
static bool ReadPage(lib_parquet::Chunkrd &rd, parquet::PageHeader &ph, algo::memptr body) {
    i32 type = ph.type.value;
    bool ok = true;
    if (type == parquet_PageType_value_DICTIONARY_PAGE) {
        ok = ReadDictPage(rd, ph, body);
    } else if (type == parquet_PageType_value_DATA_PAGE) {
        ok = ReadPageV1(rd, ph, body);
    } else if (type == parquet_PageType_value_DATA_PAGE_V2) {
        ok = ReadPageV2(rd, ph, body);
    } else if (type != parquet_PageType_value_INDEX_PAGE) {
        ok = false;
        ChunkErr(rd, tempstr() << "a page of type " << type << ", which the format does not define");
    }
    return ok;
}

// Whether chunk META starts with a dictionary page.  A writer with no dictionary may
// still write dictionary_page_offset as 0.
static bool DictFirstQ(parquet::ColumnMetaData &meta) {
    return parquet::dictionary_page_offset_PresentQ(meta) && meta.dictionary_page_offset >= 4
        && meta.dictionary_page_offset <= meta.data_page_offset;
}

// Return the offset of the first page of chunk META: its dictionary page, if any, else
// its first data page.
static i64 ChunkStart(parquet::ColumnMetaData &meta) {
    return DictFirstQ(meta) ? meta.dictionary_page_offset : meta.data_page_offset;
}

// Take the next page of the chunk of RD from the front of BUF into PH and BODY, BODY
// pointing into BUF, or for an encrypted chunk into PLAIN, the opened page module: the
// header module, then the page module, the dictionary page first when the chunk has
// one, then the data pages by ordinal.  A page whose header has a crc must match it: the
// CRC-32 of the bytes the file stores, the page module of an encrypted chunk.  Return
// false with Chunkrd.err for a header that does not parse, a page past the end of the
// file, a page that does not match its CRC, or a module that does not open.
static bool TakePage(lib_parquet::Chunkrd &rd, algo::memptr &buf, parquet::PageHeader &ph, algo::ByteAry &plain, algo::memptr &body) {
    bool sealed = ch_N(rd.key) > 0;
    bool dict = rd.dictfirst;
    lib_parquet::FFile &file = *rd.p_file;
    i32 ci = i32(col_rowid_Get(file, *rd.p_col));
    algo::ByteAry head;
    bool ok = true;
    if (sealed) {
        ok = lib_parquet::OpenModule(file.crypt, rd.key, dict ? lib_parquet_Module_value_dicthead : lib_parquet_Module_value_datahead, rd.rg, ci, rd.npage, buf, head);
    }
    algo::memptr hbuf = sealed ? ary_Getary(head) : buf;
    ok = ok && parquet::PageHeader_ThriftDecode(ph, hbuf);
    if (!sealed) {
        buf = hbuf;
    }
    ok = ok && (!sealed || dict == (ph.type.value == parquet_PageType_value_DICTIONARY_PAGE));
    i32 csize = ph.compressed_page_size;
    ok = ok && csize >= 0 && csize <= i64(buf.n_elems);
    if (!ok) {
        ChunkErr(rd, "a page header does not parse or open, or its page passes the end of the file");
    }
    body = ok ? algo::memptr(buf.elems, csize) : algo::memptr();
    buf = ok ? algo::RestFrom(buf, csize) : algo::memptr();
    if (ok && parquet::crc_PresentQ(ph) && algo::CRC32IEEEOf(body) != u32(ph.crc)) {
        ok = false;
        ChunkErr(rd, "a page does not match its CRC");
    }
    if (ok && sealed) {
        algo::memptr module = body;
        ok = lib_parquet::OpenModule(file.crypt, rd.key, dict ? lib_parquet_Module_value_dictpage : lib_parquet_Module_value_datapage, rd.rg, ci, rd.npage, module, plain);
        ok = ok && module.n_elems == 0;
        body = ary_Getary(plain);
        if (!ok) {
            ChunkErr(rd, "a page module does not open: a wrong key, or damaged data");
        }
    }
    rd.dictfirst = false;
    if (!dict) {
        rd.npage++;
    }
    return ok;
}

// Return whether chunk metadata META describes column COL of FILE: the physical type of
// the column's node, and the column's path, compared name by name.
static bool ChunkColQ(lib_parquet::FFile &file, lib_parquet::Col &col, parquet::ColumnMetaData &meta) {
    bool ret = meta.type.value == node_qFind(file, col.node).elem.type.value && parquet::path_in_schema_N(meta) == ary_N(col.path);
    for (i64 i = 0; ret && i < ary_N(col.path); i++) {
        ret = parquet::path_in_schema_qFind(meta, i) == ary_qFind(col.path, i);
    }
    return ret;
}

// Decode the pages of chunk CC, column COLIDX of row group RG, in DATA, the whole file,
// into its column's levels and values: a dictionary page, if any, then the data pages,
// of version 1 or 2, until they hold the chunk's num_values (ReadPage).  An encrypted
// chunk opens its metadata and its pages under the key of ChunkKey (TakePage).  A
// chunk whose file_path names another file refuses, since the reader holds one file.  Each page takes
// its inflated size, two bytes per entry and the bytes of its decoded values from BUDGET,
// the bytes left to the file; a page past it is refused, since a few stored bytes can
// name gigabytes, and a footer can list one page in any number of row groups.
bool lib_parquet::ReadChunk(lib_parquet::FFile &file, parquet::ColumnChunk &cc, i64 colidx, i32 rg, algo::memptr data, i64 &budget, algo::cstring &err) {
    algo::cstring key;
    bool keyok = lib_parquet::ChunkKey(file, cc, colidx, rg, key, err);
    parquet::ColumnMetaData &meta = cc.meta_data;
    lib_parquet::Col &col = col_qFind(file, colidx);
    ary_RemoveAll(col.def);
    ary_RemoveAll(col.rep);
    ary_RemoveAll(col.val);
    ary_RemoveAll(col.dict);
    dictoff_RemoveAll(col);
    col.hasdict = false;
    col.rd_level = 0;
    col.rd_val = 0;
    lib_parquet::Chunkrd rd;
    rd.p_file = &file;
    rd.p_col = &col;
    rd.p_codec = lib_parquet::ind_pqcodec_id_Find(meta.codec.value);
    rd.rg = rg;
    rd.width = col.p_ptype ? lib_parquet::ValueWidth(file, col) : 0;
    rd.budget = budget;
    rd.left = meta.num_values;
    rd.key = key;
    rd.dictfirst = DictFirstQ(meta);
    i64 start = ChunkStart(meta);
    bool elsewhere = parquet::file_path_PresentQ(cc) && ch_N(cc.file_path) > 0;
    bool same = keyok && ChunkColQ(file, col, meta);
    bool ok = same && !elsewhere && col.p_ptype && rd.p_codec && start >= 4 && start < i64(data.n_elems);
    if (!keyok) {
        ChunkErr(rd, "its key or metadata does not open");
    } else if (!same) {
        ChunkErr(rd, tempstr() << "the chunk's metadata names physical type " << parquet::value_ToCstr(meta.type)
                 << " or a path, and the schema names others");
    } else if (elsewhere) {
        ChunkErr(rd, tempstr() << "the chunk is in file " << cc.file_path << "; lib_parquet reads one file");
    } else if (!col.p_ptype) {
        ChunkErr(rd, "a physical type with no row of serdedb.pqtype");
    } else if (!rd.p_codec) {
        ChunkErr(rd, tempstr() << "codec " << parquet::value_ToCstr(meta.codec) << " has no row of serdedb.pqcodec; lib_parquet does not read it");
    } else if (!ok) {
        ChunkErr(rd, "the chunk starts outside the file");
    }
    algo::memptr buf = ok ? algo::RestFrom(data, start) : algo::memptr();
    while (ok && rd.left > 0) {
        parquet::PageHeader ph;
        algo::ByteAry plain;
        algo::memptr body;
        ok = TakePage(rd, buf, ph, plain, body);
        ok = ok && ReadPage(rd, ph, body);
    }
    budget = rd.budget;
    algo::SetIfEmpty(err, rd.err);
    return ok;
}

// Take the next level pair of leaf COL as REP and DEF without consuming it; false at
// the end of the chunk.
static bool PeekLevel(lib_parquet::Col &col, u8 &rep, u8 &def) {
    bool ok = col.rd_level < ary_N(col.def);
    rep = ok ? col.rep.ary_elems[col.rd_level] : 0;
    def = ok ? col.def.ary_elems[col.rd_level] : 0;
    return ok;
}

// Consume one level pair from every leaf below node NI: an absent value.
static void SkipEntry(lib_parquet::FFile &file, i32 ni) {
    lib_parquet::Node &node = node_qFind(file, ni);
    for (i32 c = node.firstleaf; c < node.firstleaf + node.nleaf; c++) {
        col_qFind(file, c).rd_level++;
    }
}

// Take the next N bytes of CTX as BYTES.
static void GetBytes(lib_parquet::Getctx &ctx, i64 n, algo::memptr &bytes) {
    ctx.ok = ctx.ok && algo::DecodeNBytes(ctx.buf, n, bytes);
}

// BOOLEAN: one byte.
void lib_parquet::pqtype_BOOLEAN_get(lib_parquet::Getctx &ctx) {
    bool b = false;
    ctx.ok = algo::DecodeBoolean(ctx.buf, b);
    ctx.p_value->i = b;
}

// INT32: four bytes, signed, as an Avro int holds them.
void lib_parquet::pqtype_INT32_get(lib_parquet::Getctx &ctx) {
    i32 v = 0;
    ctx.ok = algo::DecodeLEI32(ctx.buf, v);
    ctx.p_value->i = v;
}

// INT64: eight bytes.
void lib_parquet::pqtype_INT64_get(lib_parquet::Getctx &ctx) {
    ctx.ok = algo::DecodeLEI64(ctx.buf, ctx.p_value->i);
}

// INT96, the timestamp of old Spark and Impala writers: eight bytes of nanoseconds in the
// day, then four bytes of the Julian day, little-endian, to the nanoseconds of a local
// timestamp.  A day past the range of i64 nanoseconds refuses (algo::JulianToUnTime).
void lib_parquet::pqtype_INT96_get(lib_parquet::Getctx &ctx) {
    i64 nanos = 0;
    u32 julian = 0;
    algo::UnTime t;
    ctx.ok = algo::DecodeLEI64(ctx.buf, nanos) && algo::DecodeLEU32(ctx.buf, julian);
    ctx.ok = ctx.ok && algo::JulianToUnTime(julian, nanos, t);
    ctx.p_value->i = t.value;
}

// FLOAT: four bytes.
void lib_parquet::pqtype_FLOAT_get(lib_parquet::Getctx &ctx) {
    float f = 0;
    ctx.ok = algo::DecodeLEF32(ctx.buf, f);
    ctx.p_value->d = f;
}

// DOUBLE: eight bytes.
void lib_parquet::pqtype_DOUBLE_get(lib_parquet::Getctx &ctx) {
    ctx.ok = algo::DecodeLEF64(ctx.buf, ctx.p_value->d);
}

// BYTE_ARRAY: a u32 length, then the bytes: a string, bytes or an enum's symbol.
void lib_parquet::pqtype_BYTE_ARRAY_get(lib_parquet::Getctx &ctx) {
    u32 n = 0;
    algo::memptr bytes;
    ctx.ok = algo::DecodeLEU32(ctx.buf, n);
    GetBytes(ctx, n, bytes);
    ctx.p_value->str = algo::memptr_ToStrptr(bytes);
}

// FIXED_LEN_BYTE_ARRAY: type_length bytes.  A half (Col.half) is also its float.
void lib_parquet::pqtype_FIXED_LEN_BYTE_ARRAY_get(lib_parquet::Getctx &ctx) {
    algo::memptr bytes;
    GetBytes(ctx, ctx.p_node->elem.type_length, bytes);
    ctx.p_value->str = algo::memptr_ToStrptr(bytes);
    if (ctx.ok && ctx.p_col->half) {
        ctx.ok = algo::DecodeLEF16(bytes, ctx.p_value->d);
    }
}

// Give VALUE, read from COL, the number its Avro type takes.  A decimal (Col.decmax)
// takes its unscaled value from the integer of an INT32 or an INT64, unsigned for a
// UINT_64, else from the big-endian bytes of a byte array, which a value past 128 bits
// refuses.  An unsigned INT32 (Col.unsig) takes its bits as a u32.  Return false for a
// value that does not convert.
static bool ConvertValue(lib_parquet::Col &col, lib_parquet::Node &node, lib_avro::Value &value) {
    bool ok = true;
    bool integer = node.elem.type.value == parquet_Type_value_INT32 || node.elem.type.value == parquet_Type_value_INT64;
    if (col.decmax > 0 && integer) {
        value.dec = col.unsig ? u128(u64(value.i)) : u128(i128(value.i));
    } else if (col.decmax > 0) {
        i128 unscaled = 0;
        algo::memptr bytes = algo::strptr_ToMemptr(value.str);
        ok = algo::DecodeBEIntN(bytes, elems_N(bytes), unscaled);
        value.dec = u128(unscaled);
    } else if (col.unsig) {
        value.i = i64(u32(value.i));
    }
    return ok;
}

// Read the next value of COL, the leaf of NODE, into VALUE, a value of Avro type TYPE,
// or of a map key, a string, when TYPE is NULL, and consume it (pqtype_<pqtype>_get,
// ConvertValue).  VALUE holds what lib_avro's walk reads for the
// Avro value the column came from: a number, the text of a string, an enum's symbol,
// bytes or a fixed, or a decimal's unscaled value.  The text points into COL.
static bool GetValue(lib_parquet::Node &node, lib_parquet::Col &col, lib_avro::FType *type, lib_avro::Value &value) {
    lib_parquet::Getctx ctx;
    ctx.p_node = &node;
    ctx.p_col = &col;
    value = lib_avro::Value();
    value.kind.value = type ? u8(type->p_kind->id) : u8(lib_avro_Kind_string);
    ctx.p_value = &value;
    ctx.buf = algo::RestFrom(ary_Getary(col.val), col.rd_val);
    ctx.ok = true;
    i64 before = ctx.buf.n_elems;
    lib_parquet::get_Call(*col.p_ptype, ctx);
    ctx.ok = ctx.ok && ConvertValue(col, node, value);
    col.rd_val += before - i64(ctx.buf.n_elems);
    col.rd_level++;
    return ctx.ok;
}

// Return the branch of union TYPE that is null when NULL_ is set, else the other one;
// the mapping gives an optional node a union of null and one type (SplitUnion).
static lib_avro::FType *UnionBranch(lib_avro::FType &type, bool null_) {
    lib_avro::FType *ret = NULL;
    ind_beg(lib_avro::type_c_branch_curs, branch, type) if (!ret && lib_avro::KindQ(branch, lib_avro_Kind_null) == null_) {
        ret = &branch;
    }ind_end;
    return ret;
}

// Send to W the value of leaf node NI of FILE, of Avro type TYPE, at the read position of
// its column.  The entry must be present.  An enum value that is no symbol of its enum
// fails the walk, with the reason in *W.err, as the walk of a body range-checks the index.
static void ReadLeaf(lib_parquet::FFile &file, lib_avro::Walk &w, i32 ni, lib_avro::FType &type) {
    lib_parquet::Node &node = node_qFind(file, ni);
    lib_parquet::Col &col = col_qFind(file, node.col);
    u8 rep = 0;
    u8 def = 0;
    w.ok = w.ok && PeekLevel(col, rep, def) && def == col.maxdef && GetValue(node, col, &type, w.value);
    lib_avro::FSymbol *symbol = w.ok && lib_avro::KindQ(type, lib_avro_Kind_enum) ? lib_avro::ind_symbol_Find(type, w.value.str) : NULL;
    if (w.ok && lib_avro::KindQ(type, lib_avro_Kind_enum) && !symbol) {
        w.ok = false;
        if (w.err) {
            algo::SetIfEmpty(*w.err, tempstr() << "column " << lib_parquet::ColPath(col) << " holds a value that is no symbol of enum " << type.fullname);
        }
    }
    w.value.i = symbol ? symbol->idx : w.value.i;
    lib_avro::SendEvent(w, type, lib_avro_Walk_event_value);
}

// Send to W the Avro record TYPE whose fields are the children of node NI of FILE, each
// field in schema order (Assemble).
static void AssembleRecord(lib_parquet::FFile &file, lib_avro::Walk &w, i32 ni, lib_avro::FType &type) {
    i32 child = ni + 1;
    lib_avro::SendEvent(w, type, lib_avro_Walk_event_begin);
    ind_beg(lib_avro::type_zd_child_curs, field, type) if (w.ok && !w.stop) {
        lib_avro::SendEvent(w, field, lib_avro_Walk_event_field);
        lib_parquet::Assemble(file, w, child, *field.p_items);
        child = node_qFind(file, child).end;
    }ind_end;
    lib_avro::SendEvent(w, type, lib_avro_Walk_event_end);
}

// Send to W one item, of Avro type TYPE, of a list whose repeated node is RI.  The item
// of a three-level list (role listrep) is the node below RI.  A repeated node that is the
// item itself (role listelem or replist) is a column, or a record of its children.
static void AssembleItem(lib_parquet::FFile &file, lib_avro::Walk &w, i32 ri, lib_avro::FType &type) {
    lib_parquet::Node &rnode = node_qFind(file, ri);
    if (rnode.role == lib_parquet_Node_role_listrep) {
        lib_parquet::Assemble(file, w, ri + 1, type);
    } else if (rnode.col >= 0) {
        ReadLeaf(file, w, ri, type);
    } else {
        AssembleRecord(file, w, ri, type);
    }
}

// Return whether repeated node GROUP, below NODE of FILE, has an item next: at the start
// (BEGIN) when the definition level of the next entry reaches the group's, else when its
// repetition level is the group's.  Each column below NODE must answer the same, since
// each holds the same items; a column that differs fails W, with the reason in *W.err.
static bool NextItemQ(lib_parquet::FFile &file, lib_avro::Walk &w, lib_parquet::Node &node, lib_parquet::Node &group, bool begin) {
    lib_parquet::Col &first = col_qFind(file, node.firstleaf);
    bool more = false;
    for (i32 c = node.firstleaf; w.ok && c < node.firstleaf + node.nleaf; c++) {
        lib_parquet::Col &col = col_qFind(file, c);
        u8 rep = 0;
        u8 def = 0;
        bool next = PeekLevel(col, rep, def) && (begin ? def >= group.def : rep == group.maxrep);
        w.ok = c == node.firstleaf || next == more;
        more = next;
        if (!w.ok && w.err) {
            algo::SetIfEmpty(*w.err, tempstr() << "column " << lib_parquet::ColPath(col) << " holds another count of items than column " << lib_parquet::ColPath(first));
        }
    }
    return w.ok && more;
}

// Send to W the events of the value of Avro TYPE at node NI of FILE, as a walk of the
// row's Avro body sends them, reading the levels and values of the columns below NI at
// their read position (the Dremel assembly).  The recursion follows the nodes BuildNode
// made, one call per node and one more per union, so MAX_DEPTH bounds it.  An enum
// value that is no symbol of its enum fails the walk, with the reason in *W.err.  A
// union is its branch: null when the optional node is absent.  A record sends each field
// in schema order (AssembleRecord).  A LIST or MAP, or a repeated field (role replist),
// sends an item per repetition of its repeated node (AssembleItem), a map item its key
// first, and an empty one sends none.
void lib_parquet::Assemble(lib_parquet::FFile &file, lib_avro::Walk &w, i32 ni, lib_avro::FType &type) {
    lib_parquet::Node &node = node_qFind(file, ni);
    lib_parquet::Col &first = col_qFind(file, node.firstleaf);
    lib_parquet::FPqrepgroup *repgroup = lib_parquet::Repgroup(node.role);
    u8 rep = 0;
    u8 def = 0;
    w.ok = w.ok && PeekLevel(first, rep, def);
    bool absent = lib_parquet::Rep(node) == parquet_FieldRepetitionType_value_OPTIONAL && def < node.def;
    lib_avro::FType *branch = lib_avro::KindQ(type, lib_avro_Kind_union) ? UnionBranch(type, absent) : NULL;
    if (!w.ok || w.stop) {
        // the walk has ended
    } else if (branch && absent) {
        SkipEntry(file, ni);
        w.value = lib_avro::Value();
        w.value.kind.value = lib_avro_Kind_null;
        lib_avro::SendEvent(w, *branch, lib_avro_Walk_event_value);
    } else if (branch) {
        lib_parquet::Assemble(file, w, ni, *branch);
    } else if (node.role == lib_parquet_Node_role_leaf) {
        ReadLeaf(file, w, ni, type);
    } else if (node.role == lib_parquet_Node_role_record) {
        AssembleRecord(file, w, ni, type);
    } else if (repgroup || node.role == lib_parquet_Node_role_replist) {
        bool keyed = repgroup && ch_N(repgroup->key) > 0;
        i32 ri = node.role == lib_parquet_Node_role_replist ? ni : ni + 1;
        lib_parquet::Node &group = node_qFind(file, ri);
        bool more = NextItemQ(file, w, node, group, true);
        lib_avro::SendEvent(w, type, lib_avro_Walk_event_begin);
        if (!more) {
            SkipEntry(file, ri);
        }
        while (w.ok && !w.stop && more) {
            lib_avro::SendEvent(w, type, lib_avro_Walk_event_item);
            if (keyed) {
                lib_parquet::Node &keynode = node_qFind(file, ni + 2);
                lib_parquet::Col &keycol = col_qFind(file, keynode.col);
                w.ok = PeekLevel(keycol, rep, def) && def == keycol.maxdef && GetValue(keynode, keycol, NULL, w.value);
                lib_avro::SendEvent(w, type, lib_avro_Walk_event_key);
                if (lib_avro::KindQ(*type.p_items, lib_avro_Kind_null)) {
                    // a map of keys alone has no value node (MapNode)
                    w.value = lib_avro::Value();
                    w.value.kind.value = lib_avro_Kind_null;
                    lib_avro::SendEvent(w, *type.p_items, lib_avro_Walk_event_value);
                } else {
                    lib_parquet::Assemble(file, w, ni + 3, *type.p_items);
                }
            } else {
                AssembleItem(file, w, ri, *type.p_items);
            }
            more = w.ok && NextItemQ(file, w, node, group, false);
        }
        lib_avro::SendEvent(w, type, lib_avro_Walk_event_end);
    } else {
        w.ok = false;
    }
}

// Find the footer of DATA, a whole Parquet file, and decode it into META, and its
// encryption into CRYPT (DecodeFooter): PAR1 at both ends, or PARE for an encrypted
// footer.
bool lib_parquet::ReadFooterAt(algo::memptr data, parquet::FileMetaData &meta, lib_parquet::Crypt &crypt, algo::cstring &err) {
    bool ok = data.n_elems >= 12 && memcmp(data.elems, data.elems + data.n_elems - 4, 4) == 0;
    bool pare = ok && memcmp(data.elems, "PARE", 4) == 0;
    ok = ok && (pare || memcmp(data.elems, "PAR1", 4) == 0);
    u32 len = 0;
    algo::memptr tail = ok ? algo::memptr(data.elems + data.n_elems - 8, 4) : algo::memptr();
    ok = ok && algo::DecodeLEU32(tail, len);
    ok = ok && i64(len) + 12 <= i64(data.n_elems);
    if (!ok) {
        algo::SetIfEmpty(err, "not a Parquet file: no PAR1 or PARE at both ends, or a footer longer than the file");
    }
    return ok && lib_parquet::DecodeFooter(algo::memptr(data.elems + data.n_elems - 8 - len, len), pare, meta, crypt, err);
}
