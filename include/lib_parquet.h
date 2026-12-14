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
// Header: include/lib_parquet.h
//

#include "include/gen/lib_parquet_gen.h"
#include "include/gen/lib_parquet_gen.inl.h"

namespace lib_parquet {
    // Deepest Avro type below the root record the schema mapping takes, one level per
    // record field, array item and map value; a union of null and one type adds none.
    // The writer (AddNode) and the reader of a footer (BuildNode) count alike.  The text
    // BuildNode makes also passes lib_avro's ParseType, whose bound counts more levels
    // (a union's branch, a type object), so a footer schema near this depth can fail there.
    // A recursive schema passes it and is refused.
    static const i32 MAX_DEPTH = 64;

    // Most bytes of levels and values one row adds to the column buffers (AddRow).  A null
    // that reaches every column below it pays two bytes for each.
    static const i64 MAX_ROW_BYTES = i64(64) << 20;
}

namespace lib_parquet { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_parquet/bloom.cpp -- The split-block bloom filter of the writer
    //

    // Return the bytes of a bloom filter for NDV distinct values at false positive rate
    // FPP: the bits the spec's formula gives, rounded up to a power of two from 32 bytes
    // to 128 MiB.
    i64 BloomBytes(i64 ndv, double fpp);

    // Set in BITS, a bloom filter's bitset, the bits of the value whose hash is HASH.
    void BloomInsert(algo::ByteAry &bits, u64 hash);

    // Whether BITS, a bloom filter's bitset of whole blocks, may hold the value whose hash is
    // HASH: every bit BloomInsert sets for it is set.  An empty bitset holds nothing.
    bool BloomHasQ(algo::memptr bits, u64 hash);

    // Write the bloom filter of the NVAL present values of COL onto OUT, sized for NDV
    // distinct values, at the end of FILE, and point META at it.  An encrypted column stores
    // the header and the bitset as modules (StoreModule).
    void WriteBloom(lib_parquet::FFile &file, lib_parquet::Col &col, i64 ndv, parquet::ColumnMetaData &meta, algo::cstring &out);

    // -------------------------------------------------------------------
    // cpp/lib_parquet/codec.cpp
    //

    // Compress page body BODY by the codec of FILE, and append it to OUT, which may hold the
    // uncompressed levels of a v2 page.  FileOpen took only a codec with a row.  A body past
    // the codec's input limit throws lib_gzip.compress_error (lib_gzip::Compress).
    void CompressPage(lib_parquet::FFile &file, algo::memptr body, algo::ByteAry &out);

    // Inflate the page body SRC, USIZE bytes inflated, by codec CODEC into OUT, and return
    // whether it inflated to exactly USIZE bytes.  A codec with no row inflates nothing.
    bool InflatePage(i32 codec, algo::memptr src, i64 usize, algo::ByteAry &out);

    // -------------------------------------------------------------------
    // cpp/lib_parquet/crypt.cpp -- Parquet modular encryption: modules, keys and the footer
    //

    // Append to OUT the module of PLAIN, of type MODULE, row group RG, column COL and page
    // PAGE, under KEY: its length, a fresh nonce, and the ciphertext, AES-CTR or AES-GCM by
    // the cipher of CRYPT.  A writer with an ordinal past two bytes, or a libcrypto failure,
    // throws.
    void SealModule(lib_parquet::Crypt &crypt, algo::strptr key, u8 module, i32 rg, i32 col, i32 page, algo::memptr plain, algo::ByteAry &out);

    // Replace BYTES, a part of column COL of FILE in row group RG, with its module of type
    // MODULE and page ordinal PAGE under the column's key (SealModule).  A column with no key
    // keeps BYTES as they are.
    void StoreModule(lib_parquet::FFile &file, lib_parquet::Col &col, u8 module, i32 rg, i32 page, algo::ByteAry &bytes);

    // Take a module from the front of BUF, decrypt it under KEY as SealModule sealed it, and
    // append the plaintext to OUT.  Return false, with BUF and OUT as they were, for an
    // ordinal past two bytes, a length past BUF, or a tag that fails: a wrong key, a wrong
    // AAD prefix, a module moved, or damaged data.  An AES-CTR body has no tag; damage to it
    // shows as a page that does not decode.
    bool OpenModule(lib_parquet::Crypt &crypt, algo::strptr key, u8 module, i32 rg, i32 col, i32 page, algo::memptr &buf, algo::ByteAry &out);

    // Set up the encryption of FILE from its Writeopt.  With a member of Writeopt.encrypt
    // set, every column is encrypted with the key of its dotted path in Writeopt.key, or
    // else with the footer key (the key of the empty path), and the file AAD is the AAD
    // prefix and 8 random bytes, which the footer holds as aad_file_unique.  ERR names keys
    // with no cipher, an encrypted file with no footer key, a key of a length AES has not,
    // a path no column has, a path given twice, and an encrypted file of more columns than
    // the two bytes of an AAD ordinal count.
    void SetWriteCrypt(lib_parquet::FFile &file, algo::cstring &err);

    // Mark each column chunk of FILE's footer with its key (crypto_metadata), and seal its
    // ColumnMetaData into encrypted_column_metadata where the footer must not show it: a
    // column with a key of its own, and every column under a plaintext footer.  An encrypted
    // footer then drops the meta_data of a column with a key of its own; a plaintext footer
    // keeps it, but for its statistics.
    void SealChunkMeta(lib_parquet::FFile &file);

    // Return the magic at both ends of FILE: PARE for an encrypted footer, else PAR1.
    algo::strptr Magic(lib_parquet::FFile &file);

    // Write the footer of FILE onto OUT, and end the file with the length of the footer and
    // the magic.  A plaintext file's footer is FileMetaData.  An encrypted footer is
    // FileCryptoMetaData, with the cipher and the footer key's metadata, then the footer
    // module.  A plaintext footer of an encrypted file names the cipher and the metadata of
    // the footer key, and ends with its signature: a fresh nonce and the AES-GCM tag of the
    // footer under the footer key.  A file whose reader supplies the AAD prefix holds none.
    void WriteFooter(lib_parquet::FFile &file, algo::cstring &out);

    // Decode FOOTER, the bytes before the length and the magic at the end of a file, into
    // META, and its encryption into CRYPT.  PARE says the footer is encrypted: it is
    // FileCryptoMetaData, then the footer module, which opens under the footer key.  A
    // plaintext footer that names a cipher has its signature after it, which must match when
    // the key hook gives the footer key; with no footer key, the reader reads the plaintext
    // columns only.
    bool DecodeFooter(algo::memptr footer, bool pare, parquet::FileMetaData &meta, lib_parquet::Crypt &crypt, algo::cstring &err);

    // Find the key of chunk CC, column COLIDX of row group RG of FILE, into KEY: empty for a
    // plaintext chunk, else the footer key, or the key the key hook gives for the column's
    // path and key_metadata.  Then open its encrypted_column_metadata, if any, into
    // meta_data.  Return false with ERR for an encrypted chunk with no key, a key of a length
    // AES has not, or metadata that does not decrypt.
    bool ChunkKey(lib_parquet::FFile &file, parquet::ColumnChunk &cc, i64 colidx, i32 rg, algo::cstring &key, algo::cstring &err);

    // -------------------------------------------------------------------
    // cpp/lib_parquet/encoding.cpp -- The decoders of page values
    //

    // Each value in full: a boolean as a bit, a BYTE_ARRAY as a u32 length and the bytes,
    // any other type as its fixed bytes.
    //     (user-implemented function, prototype is in amc-generated header)
    // void pqencoding_PLAIN_decode(lib_parquet::Decodectx &ctx); // serdedb.pqencoding:PLAIN

    // Booleans as RLE / bit-packed runs of width 1, after a u32 length.
    // void pqencoding_RLE_decode(lib_parquet::Decodectx &ctx); // serdedb.pqencoding:RLE

    // Indices into the dictionary page: a byte with their bit width, then RLE / bit-packed
    // runs.  Each index appends its dictionary entry.
    // void pqencoding_RLE_DICTIONARY_decode(lib_parquet::Decodectx &ctx); // serdedb.pqencoding:RLE_DICTIONARY

    // The deprecated name of RLE_DICTIONARY in a data page.
    // void pqencoding_PLAIN_DICTIONARY_decode(lib_parquet::Decodectx &ctx); // serdedb.pqencoding:PLAIN_DICTIONARY

    // INT32 and INT64 as bit-packed differences from the value before.
    // void pqencoding_DELTA_BINARY_PACKED_decode(lib_parquet::Decodectx &ctx); // serdedb.pqencoding:DELTA_BINARY_PACKED

    // The lengths as DELTA_BINARY_PACKED, then the bytes of every value, one after the other.
    // void pqencoding_DELTA_LENGTH_BYTE_ARRAY_decode(lib_parquet::Decodectx &ctx); // serdedb.pqencoding:DELTA_LENGTH_BYTE_ARRAY

    // The length of the prefix each value shares with the value before, and the suffix that
    // follows it (DELTA_LENGTH_BYTE_ARRAY), for BYTE_ARRAY and FIXED_LEN_BYTE_ARRAY.
    // void pqencoding_DELTA_BYTE_ARRAY_decode(lib_parquet::Decodectx &ctx); // serdedb.pqencoding:DELTA_BYTE_ARRAY

    // Byte k of every value, then byte k+1: for a type of fixed width.
    // void pqencoding_BYTE_STREAM_SPLIT_decode(lib_parquet::Decodectx &ctx); // serdedb.pqencoding:BYTE_STREAM_SPLIT

    // -------------------------------------------------------------------
    // cpp/lib_parquet/level.cpp
    //

    // Bits that hold a level up to MAX.
    int BitWidth(int max);

    // Encode VALS, little-endian integers of NBYTE bytes (1 or 4), each WIDTH bits (1 to
    // 32), onto OUT in the hybrid encoding: a run of eight or more equal values as one RLE
    // run, the rest as bit-packed groups of eight.  Only the last group is padded past the
    // values' end, where a reader stops at its count.
    void HybridEncode(algo::memptr vals, int nbyte, int width, algo::ByteAry &out);

    // Encode the levels LEV, each WIDTH bits, onto OUT in the hybrid encoding (HybridEncode).
    void RleEncode(algo::memptr lev, int width, algo::ByteAry &out);

    // Return the WIDTH bits of P from bit BITOFF, lowest bit first (Parquet's bit packing).
    // WIDTH is at most 64.
    u64 GetBits(const u8 *p, u64 bitoff, int width);

    // Decode COUNT values of WIDTH bits, 0 to 32, from the RLE / bit-packed hybrid at the
    // front of BUF onto OUT, each a little-endian integer of NBYTE bytes (1 or 4), and
    // advance BUF past the runs read.  A value above MAX breaks the page.  The last
    // bit-packed group pads past COUNT, and an RLE run may pass it; the decode stops at COUNT.
    bool HybridDecode(algo::memptr &buf, int width, i64 count, u32 max, int nbyte, algo::ByteAry &out);

    // Decode COUNT levels of WIDTH bits from the hybrid encoding in BUF onto LEV.  A level
    // above MAX breaks the page.
    bool RleDecode(algo::memptr buf, int width, i64 count, int max, algo::ByteAry &lev);

    // Decode COUNT levels of WIDTH bits from the deprecated BIT_PACKED encoding at the front
    // of BUF onto LEV, and advance BUF past them.  The levels pack from the highest bit of
    // each byte, with no header and no length.  A level above MAX breaks the page.
    bool BitPackedDecode(algo::memptr &buf, int width, i64 count, int max, algo::ByteAry &lev);

    // -------------------------------------------------------------------
    // cpp/lib_parquet/main.cpp
    //

    // Open a Parquet file whose rows are bodies of Avro SCHEMA, and return it.  OPT gives the
    // codec and its level, the page size, the dictionary limit, the bloom columns, the
    // sorting columns, and the cipher and keys of an encrypted file (SetWriteCrypt).  The
    // file keeps a pointer to SCHEMA, which outlives it.  The footer
    // holds the schema's text under the key parquet.avro.schema, where parquet-avro writes
    // it and ReadJson reads it.  These return NULL with the reason in ERR:
    // - a codec with no row of serdedb.pqcodec;
    // - a top-level type that is no record, or a record with no fields;
    // - a union of two types besides null, or a field of type null;
    // - a fixed of size 0 or past 1 MiB;
    // - a recursive schema, or one deeper than MAX_DEPTH types;
    // - more than 100000 nodes, or more than 4 MiB of column paths;
    // - a bloom column that is no column path, or a BOOLEAN one;
    // - a sorting column past the columns;
    // - keys with no cipher, a cipher with no footer key, a key of a length AES has not, or
    // a key of a path no column has;
    // - an encrypted file of more than 32768 columns.
    lib_parquet::FFile *FileOpen(lib_avro::FSchema &schema, lib_parquet::Writeopt &opt, algo::cstring &err);

    // Begin a row of FILE whose values the caller sends as the events of W, a walk of one
    // record of FILE's schema: lib_avro::SendEvent with each event in the order
    // lib_avro::WalkBody sends them for a body (begin of the root record, each field and its
    // value, end).  W's consumer becomes the shredder and W's err the row's why, and W may
    // have walked earlier rows.  A row begun and not ended (RowEnd) is cut first, and its
    // walk stops at its next event (ShredEvent).  RowEnd keeps or cuts the row.
    void RowBegin(lib_parquet::FFile &file, lib_avro::Walk &w);

    // End the row RowBegin began in FILE: keep it when its events filled every column and
    // closed the root record, or cut it back (CutRow) and leave the reason in WHY.  WHY may
    // hold the caller's reason for the row to fail, which fails it too; a failure of the
    // shred replaces that reason.  Return whether the row is kept.  With no row begun, it
    // changes nothing and fails with the reason.  An encrypted file fails a row for a row
    // group past the two bytes of an AAD ordinal.  The row's walk stops at its next event.
    bool RowEnd(lib_parquet::FFile &file, algo::cstring &why);

    // Shred BODY, the Avro binary of one record of FILE's schema, into the column buffers of
    // FILE as one row, and return whether it decoded whole.  WriteGroup writes the rows the
    // columns hold as one row group.  A body that does not decode, that holds bytes past its
    // record, that holds a value with no Parquet form (a decimal of more digits than its
    // precision, a float16 that rounds past 65504), or whose levels and values pass MAX_ROW_BYTES, adds nothing (CutRow) and
    // leaves the reason in ERR, as RowEnd does.  The walk of the body sends the row's events
    // (RowBegin).
    bool AddRow(lib_parquet::FFile &file, algo::memptr body, algo::cstring &err);

    // Write the rows the column buffers of FILE hold (AddRow, RowEnd) onto OUT as one row
    // group, and empty the buffers.  With no rows held it writes nothing.  A row begun and
    // not ended (RowBegin) is cut first.
    void WriteGroup(lib_parquet::FFile &file, algo::cstring &out);

    // Return the bytes of the rows the column buffers of FILE hold: levels and values.
    i64 ByteN(lib_parquet::FFile &file);

    // Return the bytes the column buffers of FILE keep allocated, held rows and room alike.
    i64 CapN(lib_parquet::FFile &file);

    // Write the rest of FILE onto OUT: the page index of every chunk (WritePageIndex), then
    // the footer with the schema, every row group, the sort order of each column and the
    // key-value pairs (SealChunkMeta, WriteFooter).  OUT then ends a whole Parquet file;
    // FILE stays for the caller to delete.  Rows still in the column buffers are lost: call
    // WriteGroup first to keep them.
    void FileClose(lib_parquet::FFile &file, algo::cstring &out);

    // Add the pair KEY, VALUE to the footer's key-value metadata of FILE.
    void AddKv(lib_parquet::FFile &file, algo::strptr key, algo::strptr value);

    // Append each row of DATA, a whole Parquet file, to OUT as one line of the JSON
    // lib_avro::PrintJson prints for the row's Avro body: a record as an object of its
    // fields, an array as an array, a map as an object, a union as its branch's value, a
    // decimal as a number.  Return whether the file read whole; on failure ERR names the
    // part that broke and OUT holds the rows read before it.  The Avro schema is the
    // footer's parquet.avro.schema, else the one the reader makes from the footer's schema
    // (OpenSchema).  The reader decodes the pages of each codec and encoding with a row
    // (ReadChunk), of a schema each of whose groups is a record, a LIST or a MAP in the
    // current or a legacy form, a repeated field (an array) or a VARIANT.  The inflated pages
    // and levels of every row group take at most MAX_BYTES together, and so do the JSON
    // lines with their newlines.  The print checks each value against the bound before it
    // prints it (lib_avro PrintStart), so OUT grows past its start by at most MAX_BYTES;
    // the row that may pass the bound (the printer keeps room for the most each value can
    // print) is cut from OUT, and the read stops there and fails.
    // The schema the reader loads is deleted at the end, unless it was loaded before.  The
    // key hook (FDb.h_key) gives the keys of an encrypted file.
    bool ReadJson(algo::memptr data, i64 max_bytes, algo::cstring &out, algo::cstring &err);

    // Set VALUE to the value of KEY in the footer's key-value metadata of DATA, a whole
    // Parquet file, and return whether the footer reads and holds KEY.  FileOpen writes
    // parquet.avro.schema there, and x2s3 writes x2.stream, x2.first_seq, x2.last_seq,
    // x2.schema and x2.n_skip (AddKv).
    bool GetKv(algo::memptr data, algo::strptr key, algo::cstring &value);

    // -------------------------------------------------------------------
    // cpp/lib_parquet/read.cpp
    //

    // Return the value of KEY in the footer's key-value metadata META, or NULL.
    algo::cstring *KvFind(parquet::FileMetaData &meta, algo::strptr key);

    // Decode the pages of chunk CC, column COLIDX of row group RG, in DATA, the whole file,
    // into its column's levels and values: a dictionary page, if any, then the data pages,
    // of version 1 or 2, until they hold the chunk's num_values (ReadPage).  An encrypted
    // chunk opens its metadata and its pages under the key of ChunkKey (TakePage).  A
    // chunk whose file_path names another file refuses, since the reader holds one file.  Each page takes
    // its inflated size, two bytes per entry and the bytes of its decoded values from BUDGET,
    // the bytes left to the file; a page past it is refused, since a few stored bytes can
    // name gigabytes, and a footer can list one page in any number of row groups.
    bool ReadChunk(lib_parquet::FFile &file, parquet::ColumnChunk &cc, i64 colidx, i32 rg, algo::memptr data, i64 &budget, algo::cstring &err);

    // BOOLEAN: one byte.
    //     (user-implemented function, prototype is in amc-generated header)
    // void pqtype_BOOLEAN_get(lib_parquet::Getctx &ctx); // serdedb.pqtype:BOOLEAN

    // INT32: four bytes, signed, as an Avro int holds them.
    // void pqtype_INT32_get(lib_parquet::Getctx &ctx); // serdedb.pqtype:INT32

    // INT64: eight bytes.
    // void pqtype_INT64_get(lib_parquet::Getctx &ctx); // serdedb.pqtype:INT64

    // INT96, the timestamp of old Spark and Impala writers: eight bytes of nanoseconds in the
    // day, then four bytes of the Julian day, little-endian, to the nanoseconds of a local
    // timestamp.  A day past the range of i64 nanoseconds refuses (algo::JulianToUnTime).
    // void pqtype_INT96_get(lib_parquet::Getctx &ctx); // serdedb.pqtype:INT96

    // FLOAT: four bytes.
    // void pqtype_FLOAT_get(lib_parquet::Getctx &ctx); // serdedb.pqtype:FLOAT

    // DOUBLE: eight bytes.
    // void pqtype_DOUBLE_get(lib_parquet::Getctx &ctx); // serdedb.pqtype:DOUBLE

    // BYTE_ARRAY: a u32 length, then the bytes: a string, bytes or an enum's symbol.
    // void pqtype_BYTE_ARRAY_get(lib_parquet::Getctx &ctx); // serdedb.pqtype:BYTE_ARRAY

    // FIXED_LEN_BYTE_ARRAY: type_length bytes.  A half (Col.half) is also its float.
    // void pqtype_FIXED_LEN_BYTE_ARRAY_get(lib_parquet::Getctx &ctx); // serdedb.pqtype:FIXED_LEN_BYTE_ARRAY

    // Send to W the events of the value of Avro TYPE at node NI of FILE, as a walk of the
    // row's Avro body sends them, reading the levels and values of the columns below NI at
    // their read position (the Dremel assembly).  The recursion follows the nodes BuildNode
    // made, one call per node and one more per union, so MAX_DEPTH bounds it.  An enum
    // value that is no symbol of its enum fails the walk, with the reason in *W.err.  A
    // union is its branch: null when the optional node is absent.  A record sends each field
    // in schema order (AssembleRecord).  A LIST or MAP, or a repeated field (role replist),
    // sends an item per repetition of its repeated node (AssembleItem), a map item its key
    // first, and an empty one sends none.
    void Assemble(lib_parquet::FFile &file, lib_avro::Walk &w, i32 ni, lib_avro::FType &type);

    // Find the footer of DATA, a whole Parquet file, and decode it into META, and its
    // encryption into CRYPT (DecodeFooter): PAR1 at both ends, or PARE for an encrypted
    // footer.
    bool ReadFooterAt(algo::memptr data, parquet::FileMetaData &meta, lib_parquet::Crypt &crypt, algo::cstring &err);

    // -------------------------------------------------------------------
    // cpp/lib_parquet/schema.cpp
    //

    // Return the repetition of NODE.  The root has none, which reads as required.
    i32 Rep(lib_parquet::Node &node);

    // Return the repeated group that is the one child of a group of role ROLE, a value of
    // lib_parquet.Node.role, or NULL when the role leaves its children free (serdedb.pqrepgroup).
    lib_parquet::FPqrepgroup *Repgroup(u8 role);

    // Return the path of COL from below the root down to its leaf, the names joined by
    // dots, as a reader of a file names the column (a.list.element), and as Writeopt.bloom,
    // Writeopt.key and Keyctx name it.
    tempstr ColPath(lib_parquet::Col &col);

    // TIME: the unit and the time zone of the row.
    //     (user-implemented function, prototype is in amc-generated header)
    // void pqlparam_TIME_set(lib_parquet::Setctx &ctx); // serdedb.pqlparam:TIME

    // TIMESTAMP: the unit and the time zone of the row.
    // void pqlparam_TIMESTAMP_set(lib_parquet::Setctx &ctx); // serdedb.pqlparam:TIMESTAMP

    // DECIMAL: the scale and precision of the Avro type, in the logical type and in the
    // element, where older readers look.  A decimal Avro calls invalid
    // (lib_avro::DecimalValidQ) refuses, and its type takes the plain row of its kind.
    // void pqlparam_DECIMAL_set(lib_parquet::Setctx &ctx); // serdedb.pqlparam:DECIMAL

    // Add to FILE the node NAME under PARENT for a value of Avro type TYPE, and every node
    // below it, DEPTH types deep; return its index.  A union of null and one type makes
    // the node optional.  A record is a group of its fields.  An array is a LIST group over
    // a repeated group over the item.  A map is a MAP group over the repeated key_value
    // group, over the key, a string, and the value.  A leaf takes its row of
    // serdedb.pqavtype (SetLeafMaybe).
    i32 AddNode(lib_parquet::FFile &file, i32 parent, algo::strptr name, lib_avro::FType *type, int depth, algo::cstring &err);

    // Read schema element EI of META, and every element below it, as nodes of FILE under
    // node PNODE, DEPTH types below the root, moving EI past them, and write onto OUT the
    // Avro type the element reads as; an optional element is a union of null
    // and that type.  The nodes keep the footer's elements, so a legacy form of a list or
    // map decodes by its own levels:
    // - a repeated field outside a LIST or MAP group is a required array of itself (role
    // replist): a column, or a record of its children (ItemNode);
    // - a LIST group, logical or converted, is an array (ListNode);
    // - a MAP group, or a group of the converted type MAP or MAP_KEY_VALUE, is a map, of
    // nulls when it holds keys alone (MapNode);
    // - another group is a record of its children, named after its element (RecordNode);
    // - a leaf is a column of the row of serdedb.pqavtype it reads as (ElemRow).
    // A form with no Avro type refuses into ERR, which names the element by its path.
    void BuildNode(parquet::FileMetaData &meta, i32 &ei, lib_parquet::FFile &file, i32 pnode, int depth, algo::cstring &out, algo::cstring &err);

    // Return whether node NI of FILE, made from the footer (BuildNode), reads as a value of
    // Avro type TYPE, and its nodes below as the types below TYPE, so the assembly of a row
    // follows both (Assemble).  An optional node is a union of null and one type; a record
    // group is a record of its children; a LIST group, or a repeated field, an array of its
    // item; a MAP group a map of its value; a leaf reads as TYPE (LeafTypeQ).  A difference
    // goes into DIFF, naming the element.
    bool TypeQ(lib_parquet::FFile &file, i32 ni, lib_avro::FType &type, algo::cstring &diff);

    // Make the nodes of the footer META, whose levels decode the file (BuildNode), and
    // return them with the Avro schema of its rows: the schema the footer holds under
    // parquet.avro.schema, whose types the nodes must read as (TypeQ), else the one the
    // walk made.  The schema loads under its text; LOADED says this call loaded
    // it, so the caller deletes it after the file (lib_avro::schema_Delete), and a run over
    // many objects holds no schema past its object.  A footer with no Avro form, or one
    // whose nodes do not read as its parquet.avro.schema, returns NULL with the reason in
    // ERR, and leaves no schema loaded that was not before.
    lib_parquet::FFile *OpenSchema(parquet::FileMetaData &meta, bool &loaded, algo::cstring &err);

    // -------------------------------------------------------------------
    // cpp/lib_parquet/stats.cpp -- Statistics, sort orders and the page index of the writer
    //

    // No order: every value equal.
    //     (user-implemented function, prototype is in amc-generated header)
    // void pqorder_none_cmp(lib_parquet::Cmpctx &ctx); // serdedb.pqorder:none

    // A signed little-endian integer of four or eight bytes.
    // void pqorder_sint_cmp(lib_parquet::Cmpctx &ctx); // serdedb.pqorder:sint

    // An unsigned little-endian integer of one, four or eight bytes.
    // void pqorder_uint_cmp(lib_parquet::Cmpctx &ctx); // serdedb.pqorder:uint

    // An IEEE 754 half, float or double; the caller keeps NaN out.
    // void pqorder_real_cmp(lib_parquet::Cmpctx &ctx); // serdedb.pqorder:real

    // Unsigned bytes, first to last; a prefix sorts first.
    // void pqorder_bytes_cmp(lib_parquet::Cmpctx &ctx); // serdedb.pqorder:bytes

    // Signed big-endian bytes of one length: the first byte is signed, the rest unsigned.
    // void pqorder_bigint_cmp(lib_parquet::Cmpctx &ctx); // serdedb.pqorder:bigint

    // Return how A compares to B by ORDER: below 0, 0 or above 0 (pqorder_<pqorder>_cmp).
    i32 Compare(lib_parquet::FPqorder &order, algo::memptr a, algo::memptr b);

    // Count V, a present value of COL, PLAIN with no length, in STAT.
    void StatValue(lib_parquet::Col &col, lib_parquet::Pagestat &stat, algo::memptr v);

    // Count in STAT the values that FROM, the statistics of a page of COL, counted: STAT then
    // holds what StatValue of each value of FROM would give, with no second comparison of
    // each value.
    void MergeStat(lib_parquet::Col &col, lib_parquet::Pagestat &stat, lib_parquet::Pagestat &from);

    // Whether the min and max of STAT go to the file: they hold, and each fits kMaxStatBytes.
    bool MinMaxQ(lib_parquet::Pagestat &stat);

    // Fill STATS from STAT of COL: the null count, and the min and max that MinMaxQ lets
    // through, exact.
    void SetStatistics(lib_parquet::Col &col, lib_parquet::Pagestat &stat, parquet::Statistics &stats);

    // Add to CI the page whose statistics are STAT; return whether the page has the min and
    // max a column index needs: a page of nulls needs none.
    bool IndexPage(lib_parquet::Col &col, lib_parquet::Pagestat &stat, parquet::ColumnIndex &ci);

    // Set the boundary order of CI, every page of which is in it: ascending when the min and
    // the max of each page with values are at least those of the page before, descending
    // when at most, else unordered.  One page or none is ascending.
    void SetBoundaryOrder(lib_parquet::Col &col, parquet::ColumnIndex &ci);

    // Write the page index of every chunk FILE holds onto OUT, before the footer: each
    // ColumnIndex, then each OffsetIndex, and point each ColumnChunk of the footer at its
    // own.  A chunk with no ColumnIndex (a page with no min or max) points at none.
    void WritePageIndex(lib_parquet::FFile &file, algo::cstring &out);

    // -------------------------------------------------------------------
    // cpp/lib_parquet/write.cpp
    //

    // A boolean: one byte per value until the page packs it into a bit.
    //     (user-implemented function, prototype is in amc-generated header)
    // void pqtype_BOOLEAN_put(lib_parquet::Putctx &ctx); // serdedb.pqtype:BOOLEAN

    // Four bytes, little-endian.  An Avro int, a date or a time-millis, within 32 bits
    // (lib_avro::ValueFitsQ).
    // void pqtype_INT32_put(lib_parquet::Putctx &ctx); // serdedb.pqtype:INT32

    // Eight bytes, little-endian.
    // void pqtype_INT64_put(lib_parquet::Putctx &ctx); // serdedb.pqtype:INT64

    // No Avro type maps to INT96 (serdedb.pqavtype).
    // void pqtype_INT96_put(lib_parquet::Putctx &ctx); // serdedb.pqtype:INT96

    // IEEE 754, four bytes.
    // void pqtype_FLOAT_put(lib_parquet::Putctx &ctx); // serdedb.pqtype:FLOAT

    // IEEE 754, eight bytes.
    // void pqtype_DOUBLE_put(lib_parquet::Putctx &ctx); // serdedb.pqtype:DOUBLE

    // A u32 length, then the bytes: a string, bytes, or an enum's symbol.  A value past
    // INT32_MAX bytes has no Parquet form.
    // void pqtype_BYTE_ARRAY_put(lib_parquet::Putctx &ctx); // serdedb.pqtype:BYTE_ARRAY

    // The bytes of a fixed; the type gives their count.  A decimal goes big-endian in the
    // declen bytes of its column; one of more digits than its precision has no Parquet form.
    // A float of a half column (Col.half) goes as the nearest half; a finite float at or past
    // 65520, which rounds past 65504, the largest half, has no Parquet form, and an infinity
    // or a NaN goes as itself.
    // void pqtype_FIXED_LEN_BYTE_ARRAY_put(lib_parquet::Putctx &ctx); // serdedb.pqtype:FIXED_LEN_BYTE_ARRAY

    // No event moves nothing.
    // void walkevent_none_shred(lib_parquet::Shredctx &ctx); // serdedb.walkevent:none

    // A leaf goes to its column.  A null is the null branch of an optional node, since
    // FileOpen refuses a field of type null, and gives every column below the node an absent
    // entry, defined to the level above the node.  The value must be the one the schema
    // allows next, of the node's type.
    // void walkevent_value_shred(lib_parquet::Shredctx &ctx); // serdedb.walkevent:value

    // A record, array or map opens at the node its value fills, repeating at the current
    // level.  It must be the value the schema allows next, of the node's type.
    // void walkevent_begin_shred(lib_parquet::Shredctx &ctx); // serdedb.walkevent:begin

    // A field of the open record fills the record's next child, and repeats with the record.
    // It must name that child's field, after the value of the field before it.
    // void walkevent_field_shred(lib_parquet::Shredctx &ctx); // serdedb.walkevent:field

    // An item of the open array or map fills the item below its repeated group, after the
    // key of a map: the first item repeats with the array or map, each other one at the
    // level of its repeated group.
    // void walkevent_item_shred(lib_parquet::Shredctx &ctx); // serdedb.walkevent:item

    // A map key is the leaf of the key column below the repeated group, with the item's
    // levels.  It comes right after the map's item.
    // void walkevent_key_shred(lib_parquet::Shredctx &ctx); // serdedb.walkevent:key

    // The open record, array or map closes; an empty array or map is present and holds
    // nothing.  A record closes after its last field's value, and the root's close ends the
    // row.
    // void walkevent_end_shred(lib_parquet::Shredctx &ctx); // serdedb.walkevent:end

    // The consumer of a row's walk: move what the event read into the columns
    // (walkevent_<walkevent>_shred), and stop the walk once the row fails or passes
    // MAX_ROW_BYTES.  Each event adds at most a level pair per leaf and one value, so a
    // check per event bounds the row.  The row takes no event once its root has closed.  A
    // walk that is not the open row's (its row ended: RowEnd, WriteGroup, a later RowBegin)
    // stops and moves nothing; the shredder never writes to such a walk's row.
    void ShredEvent(lib_parquet::Shredctx &ctx, lib_avro::Walk &w);

    // Append BYTES to OUT.
    void AppendBytes(algo::cstring &out, algo::ByteAry &bytes);

    // Write the magic that starts the file (Magic), if nothing is written yet.
    void BeginFile(lib_parquet::FFile &file, algo::cstring &out);

    // Bytes of one PLAIN value of COL in Col.val: the type's width, or the type_length of a
    // FIXED_LEN_BYTE_ARRAY; 0 for a BYTE_ARRAY, whose values each have a u32 length.
    i32 ValueWidth(lib_parquet::FFile &file, lib_parquet::Col &col);

    // Return present value I of COL as Col.val holds it, PLAIN: a BYTE_ARRAY with its length.
    algo::memptr ValueAt(lib_parquet::Col &col, i64 i);

    // Return present value I of COL with no length: the bytes statistics and bloom filters
    // take.
    algo::memptr ValueBody(lib_parquet::FFile &file, lib_parquet::Col &col, i64 i);

    // Write the levels and values the columns of FILE hold, NROW rows, onto OUT as a row
    // group (WriteChunk), and add its RowGroup to the footer.  A page over 2 GiB has no
    // size a page header holds: a row of that size refuses.
    void WritePages(lib_parquet::FFile &file, i64 nrow, algo::cstring &out);

    // Empty the levels and values of every column of FILE, and set its count of buffered
    // rows (FFile.nrow) to 0.
    void ClearCols(lib_parquet::FFile &file);

    // Mark where the next row starts in each column of FILE, so CutRow can take it back,
    // and start the count of its bytes (FFile.rowbyte) at zero.
    void MarkRow(lib_parquet::FFile &file);

    // Cut each column of FILE back to the mark of MarkRow, taking out a row that failed.
    void CutRow(lib_parquet::FFile &file);
}
