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
// Source: cpp/lib_parquet/main.cpp
//
// A Parquet file has three parts:
// - the magic "PAR1", or "PARE" for an encrypted footer;
// - the row groups;
// - the footer, its length as a u32, and the magic again.
// The footer is a Thrift struct (FileMetaData) in the compact protocol.  The footer and
// the page headers are structs of the protocol ns parquet.  amc's Thrift codec writes
// and reads them.
//
// A row group holds one column chunk for each leaf of the schema.
// - The writer writes a chunk as a dictionary page when the distinct values fit
//   Writeopt.dictmax, then data pages (version 2) of about Writeopt.pagesize bytes.
// - A data page holds the repetition levels, the definition levels and the values:
//   dictionary indices (RLE_DICTIONARY) or PLAIN.  The levels stay uncompressed, the
//   file's codec compresses the values, and the page header holds its CRC-32 and
//   statistics.
// - A chunk the caller names in Writeopt.bloom ends with a split-block bloom filter.
// - Before the footer, the page index: a ColumnIndex and an OffsetIndex of each chunk.
// - The reader also reads data pages of version 1, and every encoding and codec with a row of serdedb.pqencoding and serdedb.pqcodec.
// - The reader reads the legacy forms of lists and maps, the converted types of old
//   writers (serdedb.pqconv), and INT96 timestamps.
// - An encrypted file holds each part of an encrypted column as a module, and its
//   footer encrypted (PARE) or signed (crypt.cpp).
//
// The schema comes from an Avro schema, as parquet-avro maps it.
// - A record becomes a group.  A union of null and one type becomes an optional node.
// - An array becomes a three-level LIST.  A map becomes a MAP of key_value groups.
// - serdedb.pqavgroup gives the role of each group kind.
// - serdedb.pqavtype gives the physical, converted and logical type of each leaf type:
//   a fixed uuid is a UUID, a fixed duration an INTERVAL.  The Avro logicalTypes json,
//   bson, geometry, geography and float16, which lib_parquet adds, name the Parquet
//   logical types Avro has none for.  For a time, the row of serdedb.timeunit gives the
//   converted type and the member of the TimeUnit.
// - The footer holds the Avro schema's text under parquet.avro.schema.
//
// FFile holds the file.
// - FFile.meta is the footer.
// - FFile.node holds the Parquet schema in the order of the footer (depth first).  Each
//   node has its SchemaElement and its Avro type.
// - FFile.col holds one column for each leaf.
//
// The source files:
// - main.cpp: the functions a caller uses: FileOpen, AddRow (or RowBegin, the events of
//   a row, and RowEnd), WriteGroup, FileClose, AddKv, ReadJson and GetKv.
// - schema.cpp: the schema.  AddNode maps Avro types to Parquet nodes.  OpenSchema
//   finds the Avro schema of a footer, and checks that its nodes are equal to the footer.
// - write.cpp: the writer (shredding, pages, footer).
// - read.cpp: the reader (pages, assembly into the events of an Avro walk).
// - level.cpp: the RLE / bit-packed hybrid, of levels and dictionary indices.
// - stats.cpp: statistics by sort order (serdedb.pqorder), and the page index.
// - bloom.cpp: the split-block bloom filter.
// - encoding.cpp: the encodings of values that the reader decodes to PLAIN.
// - codec.cpp: the compression of pages.
// - crypt.cpp: the modular encryption: modules, keys and the footer.
// The schema mapping recurses once for each level of the schema and stops past
// lib_parquet::MAX_DEPTH.  The assembly recurses over the nodes the mapping made, once
// per node and once more per union, so the same bound holds it.

#include "include/algo.h"
#include "include/lib_avro.h"
#include "include/lib_parquet.h"

// Mark each column of FILE whose dotted path Writeopt.bloom names, comma-separated, for
// a bloom filter.  A path no column has, or a BOOLEAN column, refuses with ERR.
static void SetBloomCols(lib_parquet::FFile &file, algo::cstring &err) {
    ind_beg(algo::Sep_curs, want, file.opt.bloom, ',') {
        bool found = false;
        ind_beg(lib_parquet::file_col_curs, col, file) {
            algo::cstring path(lib_parquet::ColPath(col));
            if (path == want) {
                found = true;
                col.bloom = true;
            }
            if (path == want && col.p_ptype->bits) {
                algo::SetIfEmpty(err, tempstr() << "bloom column " << want << " is BOOLEAN; a bloom filter holds no boolean");
            }
        }ind_end;
        if (!found && ch_N(want) > 0) {
            algo::SetIfEmpty(err, tempstr() << "bloom column " << want << " is no column path of the schema");
        }
    }ind_end;
}

// Refuse with ERR a sorting column of FILE's Writeopt past the columns of the schema.
static void CheckSorting(lib_parquet::FFile &file, algo::cstring &err) {
    ind_beg(lib_parquet::Writeopt_sorting_curs, sc, file.opt) {
        if (sc.column_idx < 0 || sc.column_idx >= lib_parquet::col_N(file)) {
            algo::SetIfEmpty(err, tempstr() << "sorting column " << sc.column_idx << " is past the " << lib_parquet::col_N(file) << " columns of the schema");
        }
    }ind_end;
}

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
//   a key of a path no column has;
// - an encrypted file of more than 32768 columns.
lib_parquet::FFile *lib_parquet::FileOpen(lib_avro::FSchema &schema, lib_parquet::Writeopt &opt, algo::cstring &err) {
    lib_parquet::FFile *ret = &lib_parquet::file_Alloc();
    ret->p_avro = &schema;
    ret->opt = opt;
    lib_avro::FType *root = schema.p_root;
    if (!lib_parquet::ind_pqcodec_id_Find(opt.codec.value)) {
        algo::SetIfEmpty(err, tempstr() << "codec " << parquet::value_ToCstr(opt.codec) << " has no row of serdedb.pqcodec; lib_parquet does not write it");
    } else if (!root || !lib_avro::KindQ(*root, lib_avro_Kind_record)) {
        algo::SetIfEmpty(err, "the schema's top-level type is not a record");
    } else {
        lib_parquet::AddNode(*ret, -1, "schema", root, 0, err);
        lib_parquet::AddKv(*ret, "parquet.avro.schema", schema.text);
    }
    if (ch_N(err) == 0) {
        SetBloomCols(*ret, err);
        CheckSorting(*ret, err);
        lib_parquet::SetWriteCrypt(*ret, err);
    }
    if (ch_N(err) > 0) {
        lib_parquet::file_Delete(*ret);
        ret = NULL;
    }
    return ret;
}

// Begin a row of FILE whose values the caller sends as the events of W, a walk of one
// record of FILE's schema: lib_avro::SendEvent with each event in the order
// lib_avro::WalkBody sends them for a body (begin of the root record, each field and its
// value, end).  W's consumer becomes the shredder and W's err the row's why, and W may
// have walked earlier rows.  A row begun and not ended (RowEnd) is cut first, and its
// walk stops at its next event (ShredEvent).  RowEnd keeps or cuts the row.
void lib_parquet::RowBegin(lib_parquet::FFile &file, lib_avro::Walk &w) {
    lib_parquet::Shredctx &ctx = file.shred;
    if (ctx.p_walk) {
        lib_parquet::CutRow(file);
    }
    lib_parquet::MarkRow(file);
    frame_RemoveAll(ctx);
    ctx.p_file = &file;
    ctx.p_walk = &w;
    ctx.cur = 0;
    ctx.rep = 0;
    ctx.ok = true;
    ctx.due = true;
    ctx.keydue = false;
    ctx.done = false;
    ctx.why = "";
    w.ok = true;
    w.stop = false;
    w.err = &ctx.why;
    lib_avro::h_event_Set2(w, ctx, lib_parquet::ShredEvent);
}

// End the row RowBegin began in FILE: keep it when its events filled every column and
// closed the root record, or cut it back (CutRow) and leave the reason in WHY.  WHY may
// hold the caller's reason for the row to fail, which fails it too; a failure of the
// shred replaces that reason.  Return whether the row is kept.  With no row begun, it
// changes nothing and fails with the reason.  An encrypted file fails a row for a row
// group past the two bytes of an AAD ordinal.  The row's walk stops at its next event.
bool lib_parquet::RowEnd(lib_parquet::FFile &file, algo::cstring &why) {
    lib_parquet::Shredctx &ctx = file.shred;
    bool open = ctx.p_walk != NULL;
    if (!open) {
        why = "no row is open: RowEnd without RowBegin";
    } else if (file.crypt.on && parquet::row_groups_N(file.meta) > INT16_MAX) {
        why = tempstr() << "an encrypted file has at most " << INT16_MAX + 1 << " row groups";
    } else if (!ctx.ok && file.rowbyte > lib_parquet::MAX_ROW_BYTES) {
        why = tempstr() << "the row passes " << lib_parquet::MAX_ROW_BYTES << " bytes of levels and values";
    } else if (!ctx.ok) {
        why = ctx.why;
    } else if (ch_N(why) == 0 && !ctx.done) {
        why = "the row ends before its root record closes";
    }
    bool ok = ch_N(why) == 0;
    if (ok) {
        file.nrow++;
    } else if (open) {
        lib_parquet::CutRow(file);
    }
    ctx.p_walk = NULL;
    return ok;
}

// Shred BODY, the Avro binary of one record of FILE's schema, into the column buffers of
// FILE as one row, and return whether it decoded whole.  WriteGroup writes the rows the
// columns hold as one row group.  A body that does not decode, that holds bytes past its
// record, that holds a value with no Parquet form (a decimal of more digits than its
// precision, a float16 that rounds past 65504), or whose levels and values pass MAX_ROW_BYTES, adds nothing (CutRow) and
// leaves the reason in ERR, as RowEnd does.  The walk of the body sends the row's events
// (RowBegin).
bool lib_parquet::AddRow(lib_parquet::FFile &file, algo::memptr body, algo::cstring &err) {
    lib_avro::Walk w;
    lib_parquet::RowBegin(file, w);
    bool walked = lib_avro::WalkBody(w, *file.p_avro, body);
    tempstr why;
    if (!walked) {
        why = "the body does not decode under its schema";
        why << (ch_N(file.shred.why) > 0 ? ": " : "") << file.shred.why;
    } else if (w.buf.n_elems > 0) {
        why = tempstr() << "the body holds " << w.buf.n_elems << " bytes past its record";
    }
    bool ok = lib_parquet::RowEnd(file, why);
    if (!ok) {
        err = why;
    }
    return ok;
}

// Write the rows the column buffers of FILE hold (AddRow, RowEnd) onto OUT as one row
// group, and empty the buffers.  With no rows held it writes nothing.  A row begun and
// not ended (RowBegin) is cut first.
void lib_parquet::WriteGroup(lib_parquet::FFile &file, algo::cstring &out) {
    if (file.shred.p_walk) {
        lib_parquet::CutRow(file);
        file.shred.p_walk = NULL;
    }
    if (file.nrow > 0) {
        lib_parquet::WritePages(file, file.nrow, out);
    }
    lib_parquet::ClearCols(file);
}

// Return the bytes of the rows the column buffers of FILE hold: levels and values.
i64 lib_parquet::ByteN(lib_parquet::FFile &file) {
    i64 ret = 0;
    ind_beg(lib_parquet::file_col_curs, col, file) {
        ret += ary_N(col.def) + ary_N(col.rep) + ary_N(col.val);
    }ind_end;
    return ret;
}

// Return the bytes the column buffers of FILE keep allocated, held rows and room alike.
i64 lib_parquet::CapN(lib_parquet::FFile &file) {
    i64 ret = 0;
    ind_beg(lib_parquet::file_col_curs, col, file) {
        ret += col.def.ary_max + col.rep.ary_max + col.val.ary_max;
    }ind_end;
    return ret;
}

// Write the rest of FILE onto OUT: the page index of every chunk (WritePageIndex), then
// the footer with the schema, every row group, the sort order of each column and the
// key-value pairs (SealChunkMeta, WriteFooter).  OUT then ends a whole Parquet file;
// FILE stays for the caller to delete.  Rows still in the column buffers are lost: call
// WriteGroup first to keep them.
void lib_parquet::FileClose(lib_parquet::FFile &file, algo::cstring &out) {
    lib_parquet::BeginFile(file, out);
    lib_parquet::WritePageIndex(file, out);
    file.meta.version = 2;
    parquet::column_orders_RemoveAll(file.meta);
    for (i64 i = 0; i < lib_parquet::col_N(file); i++) {
        parquet::type_order_SetPresent(parquet::column_orders_Alloc(file.meta));
    }
    parquet::column_orders_SetPresent(file.meta);
    parquet::schema_RemoveAll(file.meta);
    ind_beg(lib_parquet::file_node_curs, node, file) {
        parquet::schema_Alloc(file.meta) = node.elem;
    }ind_end;
    parquet::created_by_Set(file.meta, "lib_parquet (AlgoX2)");
    lib_parquet::SealChunkMeta(file);
    lib_parquet::WriteFooter(file, out);
}

// Add the pair KEY, VALUE to the footer's key-value metadata of FILE.
void lib_parquet::AddKv(lib_parquet::FFile &file, algo::strptr key, algo::strptr value) {
    parquet::KeyValue &kv = parquet::key_value_metadata_Alloc(file.meta);
    kv.key = key;
    kv.value = value;
    parquet::key_value_metadata_SetPresent(file.meta);
}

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
bool lib_parquet::ReadJson(algo::memptr data, i64 max_bytes, algo::cstring &out, algo::cstring &err) {
    parquet::FileMetaData meta;
    lib_parquet::Crypt crypt;
    bool ok = lib_parquet::ReadFooterAt(data, meta, crypt, err);
    bool loaded = false;
    lib_parquet::FFile *file = ok ? lib_parquet::OpenSchema(meta, loaded, err) : NULL;
    lib_avro::FSchema *schema = file ? file->p_avro : NULL;
    ok = file != NULL;
    if (ok) {
        file->crypt = crypt;
    }
    i64 budget = max_bytes;
    i64 limit = ch_N(out) + max_bytes;
    for (i32 rg = 0; ok && rg < parquet::row_groups_N(meta); rg++) {
        parquet::RowGroup &group = parquet::row_groups_qFind(meta, rg);
        ok = parquet::columns_N(group) == col_N(*file);
        if (!ok) {
            algo::SetIfEmpty(err, "the row groups do not each hold one column chunk per column");
        }
        for (i64 c = 0; ok && c < col_N(*file); c++) {
            ok = lib_parquet::ReadChunk(*file, parquet::columns_qFind(group, c), c, rg, data, budget, err);
        }
        for (i64 row = 0; ok && row < group.num_rows; row++) {
            i64 start = ch_N(out);
            lib_avro::Walk w;
            w.err = &err;
            // one byte of the bound is the row's newline
            lib_avro::PrintStart(w, out, limit - 1 - start);
            lib_parquet::Assemble(*file, w, 0, *file->p_avro->p_root);
            ok = w.ok && !w.stop;
            if (w.stop) {
                algo::SetIfEmpty(err, tempstr() << "the JSON of the file may pass " << max_bytes << " bytes at row " << row << " of row group " << rg);
            }
            if (ok) {
                out << "\n";
            } else {
                out.ch_n = start;
            }
        }
        // the footer's row count must use up each column, so a row the count leaves out is
        // refused, never dropped
        for (i64 c = 0; ok && c < col_N(*file); c++) {
            lib_parquet::Col &col = col_qFind(*file, c);
            ok = col.rd_level == ary_N(col.def) && col.rd_val == ary_N(col.val);
            if (!ok) {
                algo::SetIfEmpty(err, tempstr() << "column " << lib_parquet::ColPath(col) << " of row group " << rg << " holds values past its " << group.num_rows << " rows");
            }
        }
        if (!ok) {
            algo::SetIfEmpty(err, tempstr() << "row group " << rg << " does not assemble");
        }
    }
    if (file) {
        lib_parquet::file_Delete(*file);
    }
    if (loaded) {
        lib_avro::schema_Delete(*schema);
    }
    return ok;
}

// Set VALUE to the value of KEY in the footer's key-value metadata of DATA, a whole
// Parquet file, and return whether the footer reads and holds KEY.  FileOpen writes
// parquet.avro.schema there, and x2s3 writes x2.stream, x2.first_seq, x2.last_seq,
// x2.schema and x2.n_skip (AddKv).
bool lib_parquet::GetKv(algo::memptr data, algo::strptr key, algo::cstring &value) {
    parquet::FileMetaData meta;
    lib_parquet::Crypt crypt;
    algo::cstring err;
    algo::cstring *found = lib_parquet::ReadFooterAt(data, meta, crypt, err) ? lib_parquet::KvFind(meta, key) : NULL;
    if (found) {
        value = *found;
    }
    return found != NULL;
}
