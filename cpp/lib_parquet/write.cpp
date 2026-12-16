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
// Source: cpp/lib_parquet/write.cpp
//
// The writer.
// - A row arrives as the events of a walk of its Avro value: lib_avro's walk of an Avro
//   body (AddRow), or a caller that sends them itself (RowBegin, lib_avro::SendEvent).
//   Each event moves a value and its levels into its column
//   (walkevent_<walkevent>_shred).  This is the Dremel shredding.  The events carry no
//   node: the shredder follows the nodes as the walk follows the schema, Shredctx.cur
//   the node the next value fills and Shredctx.frame the records, arrays and maps open
//   above it.  Each event must be the one the schema allows next, of the node's Avro
//   type (CheckEvent), and each value must be one its type allows (lib_avro::ValueFitsQ),
//   so a caller's events fill every column of the row with values of their types or
//   fail it.
// - The physical type of a column appends each value (pqtype_<pqtype>_put).
// - WritePages writes the columns as one row group.  Each column chunk is a dictionary
//   page when the distinct values fit Writeopt.dictmax, then v2 data pages of about
//   Writeopt.pagesize bytes of values that end where a row ends, each with statistics
//   and a CRC-32, then a bloom filter when Writeopt.bloom names the column.  A v2 page
//   stores its levels uncompressed and gives its row count, so a reader skips a page
//   with no inflate.  The page
//   index of the chunk waits in FFile.chunkindex until FileClose writes it.
// - The main functions (main.cpp) call these: AddRow shreds a row into the columns,
//   WriteGroup writes them as a row group, and FileClose writes the footer.

#include "include/algo.h"
#include <cmath>
#include "include/lib_avro.h"
#include "include/lib_parquet.h"

// Append one level pair to COL, a column of FILE, and count each level (Col.rephist,
// Col.defhist).
static void PutLevel(lib_parquet::FFile &file, lib_parquet::Col &col, u8 rep, u8 def) {
    ary_Alloc(col.rep) = rep;
    ary_Alloc(col.def) = def;
    rephist_qFind(col, rep)++;
    defhist_qFind(col, def)++;
    file.rowbyte += 2;
}

// Append to every leaf below node NI the levels of an absent value: repetition REP,
// definition DEF, and no value.
static void EmitNull(lib_parquet::FFile &file, i32 ni, u8 rep, u8 def) {
    lib_parquet::Node &node = node_qFind(file, ni);
    for (i32 c = node.firstleaf; c < node.firstleaf + node.nleaf; c++) {
        PutLevel(file, col_qFind(file, c), rep, def);
    }
}

// A boolean: one byte per value until the page packs it into a bit.
void lib_parquet::pqtype_BOOLEAN_put(lib_parquet::Putctx &ctx) {
    ary_Alloc(ctx.p_col->val) = u8(ctx.p_value->i != 0);
}

// Four bytes, little-endian.  An Avro int, a date or a time-millis, within 32 bits
// (lib_avro::ValueFitsQ).
void lib_parquet::pqtype_INT32_put(lib_parquet::Putctx &ctx) {
    algo::EncodeLEI32(ctx.p_col->val, i32(ctx.p_value->i));
}

// Eight bytes, little-endian.
void lib_parquet::pqtype_INT64_put(lib_parquet::Putctx &ctx) {
    algo::EncodeLEI64(ctx.p_col->val, ctx.p_value->i);
}

// No Avro type maps to INT96 (serdedb.pqavtype).
void lib_parquet::pqtype_INT96_put(lib_parquet::Putctx &ctx) {
    ctx.ok = false;
}

// IEEE 754, four bytes.
void lib_parquet::pqtype_FLOAT_put(lib_parquet::Putctx &ctx) {
    algo::EncodeLEF32(ctx.p_col->val, float(ctx.p_value->d));
}

// IEEE 754, eight bytes.
void lib_parquet::pqtype_DOUBLE_put(lib_parquet::Putctx &ctx) {
    algo::EncodeLEF64(ctx.p_col->val, ctx.p_value->d);
}

// A u32 length, then the bytes: a string, bytes, or an enum's symbol.  A value past
// INT32_MAX bytes has no Parquet form.
void lib_parquet::pqtype_BYTE_ARRAY_put(lib_parquet::Putctx &ctx) {
    algo::memptr bytes = algo::strptr_ToMemptr(ctx.p_value->str);
    ctx.ok = bytes.n_elems <= INT32_MAX;
    if (ctx.ok) {
        algo::EncodeLEU32(ctx.p_col->val, u32(bytes.n_elems));
        ary_Addary(ctx.p_col->val, bytes);
    }
}

// The bytes of a fixed; the type gives their count.  A decimal goes big-endian in the
// declen bytes of its column; one of more digits than its precision has no Parquet form.
// A float of a half column (Col.half) goes as the nearest half; a finite float at or past
// 65520, which rounds past 65504, the largest half, has no Parquet form, and an infinity
// or a NaN goes as itself.
void lib_parquet::pqtype_FIXED_LEN_BYTE_ARRAY_put(lib_parquet::Putctx &ctx) {
    lib_parquet::Col &col = *ctx.p_col;
    i128 dec = i128(ctx.p_value->dec);
    if (col.declen > 0) {
        ctx.ok = dec < i128(col.decmax) && dec > -i128(col.decmax);
    }
    if (col.declen > 0 && ctx.ok) {
        algo::EncodeBEIntN(col.val, dec, col.declen);
    } else if (col.half) {
        double d = ctx.p_value->d;
        ctx.ok = !std::isfinite(d) || std::fabs(d) < 65520.0;
        if (ctx.ok) {
            algo::EncodeLEF16(col.val, d);
        }
    } else if (ctx.ok) {
        ary_Addary(col.val, algo::strptr_ToMemptr(ctx.p_value->str));
    }
}

// Move the walk's value into the column of leaf node NI at the current repetition level:
// the column's physical type appends it (pqtype_<pqtype>_put).  A value its Avro type
// does not allow (lib_avro::ValueFitsQ), or one with no Parquet form, fails the row, and
// the row's why names it.  A body's walk reads only values of their types; a caller's
// events can carry any value.
static void PutLeaf(lib_parquet::Shredctx &ctx, i32 ni) {
    lib_parquet::FFile &file = *ctx.p_file;
    lib_parquet::Node &node = node_qFind(file, ni);
    lib_avro::FType &type = *ctx.p_walk->p_type;
    lib_parquet::Putctx put;
    put.p_col = &col_qFind(file, node.col);
    put.p_value = &ctx.p_walk->value;
    put.ok = lib_avro::ValueFitsQ(type, *put.p_value);
    if (!put.ok) {
        algo::SetIfEmpty(ctx.why, tempstr() << "field " << node.elem.name << " holds a value that Avro type "
                         << type.p_kind->avkind << " does not allow");
    } else {
        i64 before = ary_N(put.p_col->val);
        lib_parquet::put_Call(*put.p_col->p_ptype, put);
        file.rowbyte += ary_N(put.p_col->val) - before;
        PutLevel(file, *put.p_col, ctx.rep, node.def);
    }
    if (!put.ok) {
        algo::SetIfEmpty(ctx.why, put.p_col->declen > 0
                         ? tempstr() << "field " << node.elem.name << " holds a decimal of more than " << node.elem.precision << " digits"
                         : put.p_col->half
                         ? tempstr() << "field " << node.elem.name << " holds a float past 65504, the largest half"
                         : tempstr() << "field " << node.elem.name << " holds a value with no Parquet form");
    }
    ctx.ok = ctx.ok && put.ok;
}

// Fail the row unless OK: the event the walk sent does not follow the schema at node
// NI.  The events of a body's walk always follow it; a caller that sends its own
// events (RowBegin) gets the reason in the row's why.
static void CheckEvent(lib_parquet::Shredctx &ctx, i32 ni, bool ok) {
    if (!ok && ctx.ok) {
        lib_parquet::FWalkevent &event = lib_parquet::ind_walkevent_id_FindX(ctx.p_walk->event);
        algo::SetIfEmpty(ctx.why, tempstr() << "event " << event.walkevent << " does not follow the schema at node "
                         << node_qFind(*ctx.p_file, ni).elem.name);
    }
    ctx.ok = ctx.ok && ok;
}

// No event moves nothing.
void lib_parquet::walkevent_none_shred(lib_parquet::Shredctx &ctx) {
    (void)ctx;
}

// A leaf goes to its column.  A null is the null branch of an optional node, since
// FileOpen refuses a field of type null, and gives every column below the node an absent
// entry, defined to the level above the node.  The value must be the one the schema
// allows next, of the node's type.
void lib_parquet::walkevent_value_shred(lib_parquet::Shredctx &ctx) {
    lib_parquet::Node &node = node_qFind(*ctx.p_file, ctx.cur);
    lib_avro::FType &type = *ctx.p_walk->p_type;
    bool null = lib_avro::KindQ(type, lib_avro_Kind_null);
    bool optional = node.elem.repetition_type.value == parquet_FieldRepetitionType_value_OPTIONAL;
    CheckEvent(ctx, ctx.cur, ctx.due && (null ? optional : node.role == lib_parquet_Node_role_leaf && &type == node.p_type));
    ctx.due = false;
    if (ctx.ok && null) {
        EmitNull(*ctx.p_file, ctx.cur, ctx.rep, u8(node.def - 1));
    } else if (ctx.ok) {
        PutLeaf(ctx, ctx.cur);
    }
}

// A record, array or map opens at the node its value fills, repeating at the current
// level.  It must be the value the schema allows next, of the node's type.
void lib_parquet::walkevent_begin_shred(lib_parquet::Shredctx &ctx) {
    lib_parquet::Node &node = node_qFind(*ctx.p_file, ctx.cur);
    bool group = node.role == lib_parquet_Node_role_record || lib_parquet::Repgroup(node.role) != NULL;
    CheckEvent(ctx, ctx.cur, ctx.due && group && ctx.p_walk->p_type == node.p_type);
    ctx.due = false;
    if (ctx.ok) {
        lib_parquet::Shframe &frame = frame_Alloc(ctx);
        frame.ni = ctx.cur;
        frame.rep = ctx.rep;
        frame.nitem = 0;
        frame.child = ctx.cur + 1;
    }
}

// A field of the open record fills the record's next child, and repeats with the record.
// It must name that child's field, after the value of the field before it.
void lib_parquet::walkevent_field_shred(lib_parquet::Shredctx &ctx) {
    lib_parquet::Shframe *frame = frame_N(ctx) > 0 ? &frame_qLast(ctx) : NULL;
    lib_parquet::Node *record = frame ? &node_qFind(*ctx.p_file, frame->ni) : NULL;
    bool fits = record && record->role == lib_parquet_Node_role_record && frame->child < record->end
        && ctx.p_walk->p_type == node_qFind(*ctx.p_file, frame->child).p_field;
    CheckEvent(ctx, frame ? frame->ni : ctx.cur, !ctx.due && !ctx.keydue && fits);
    if (ctx.ok) {
        ctx.cur = frame->child;
        frame->child = node_qFind(*ctx.p_file, ctx.cur).end;
        ctx.rep = frame->rep;
        ctx.due = true;
    }
}

// An item of the open array or map fills the item below its repeated group, after the
// key of a map: the first item repeats with the array or map, each other one at the
// level of its repeated group.
void lib_parquet::walkevent_item_shred(lib_parquet::Shredctx &ctx) {
    lib_parquet::Shframe *frame = frame_N(ctx) > 0 ? &frame_qLast(ctx) : NULL;
    lib_parquet::Node *node = frame ? &node_qFind(*ctx.p_file, frame->ni) : NULL;
    lib_parquet::FPqrepgroup *repgroup = node ? lib_parquet::Repgroup(node->role) : NULL;
    CheckEvent(ctx, frame ? frame->ni : ctx.cur, !ctx.due && !ctx.keydue && repgroup && ctx.p_walk->p_type == node->p_type);
    if (ctx.ok) {
        bool keyed = ch_N(repgroup->key) > 0;
        ctx.rep = frame->nitem == 0 ? frame->rep : node_qFind(*ctx.p_file, frame->ni + 1).maxrep;
        frame->nitem++;
        ctx.cur = frame->ni + (keyed ? 3 : 2);
        ctx.keydue = keyed;
        ctx.due = !keyed;
    }
}

// A map key is the leaf of the key column below the repeated group, with the item's
// levels.  It comes right after the map's item.
void lib_parquet::walkevent_key_shred(lib_parquet::Shredctx &ctx) {
    lib_parquet::Shframe *frame = frame_N(ctx) > 0 ? &frame_qLast(ctx) : NULL;
    CheckEvent(ctx, frame ? frame->ni : ctx.cur, ctx.keydue && frame && ctx.p_walk->p_type == node_qFind(*ctx.p_file, frame->ni).p_type);
    ctx.keydue = false;
    if (ctx.ok) {
        PutLeaf(ctx, frame->ni + 2);
        ctx.due = true;
    }
}

// The open record, array or map closes; an empty array or map is present and holds
// nothing.  A record closes after its last field's value, and the root's close ends the
// row.
void lib_parquet::walkevent_end_shred(lib_parquet::Shredctx &ctx) {
    lib_parquet::Shframe *frame = frame_N(ctx) > 0 ? &frame_qLast(ctx) : NULL;
    lib_parquet::Node *node = frame ? &node_qFind(*ctx.p_file, frame->ni) : NULL;
    bool whole = node && (node->role != lib_parquet_Node_role_record || frame->child == node->end);
    CheckEvent(ctx, frame ? frame->ni : ctx.cur, !ctx.due && !ctx.keydue && whole && ctx.p_walk->p_type == node->p_type);
    if (ctx.ok && lib_parquet::Repgroup(node->role) && frame->nitem == 0) {
        EmitNull(*ctx.p_file, frame->ni + 1, frame->rep, node->def);
    }
    if (ctx.ok) {
        frame_RemoveLast(ctx);
        ctx.done = frame_N(ctx) == 0;
    }
}

// The consumer of a row's walk: move what the event read into the columns
// (walkevent_<walkevent>_shred), and stop the walk once the row fails or passes
// MAX_ROW_BYTES.  Each event adds at most a level pair per leaf and one value, so a
// check per event bounds the row.  The row takes no event once its root has closed.  A
// walk that is not the open row's (its row ended: RowEnd, WriteGroup, a later RowBegin)
// stops and moves nothing; the shredder never writes to such a walk's row.
void lib_parquet::ShredEvent(lib_parquet::Shredctx &ctx, lib_avro::Walk &w) {
    if (&w != ctx.p_walk) {
        w.stop = true;
    } else {
        CheckEvent(ctx, 0, !ctx.done);
        if (ctx.ok) {
            lib_parquet::shred_Call(lib_parquet::ind_walkevent_id_FindX(w.event), ctx);
        }
        ctx.ok = ctx.ok && ctx.p_file->rowbyte <= lib_parquet::MAX_ROW_BYTES;
        w.stop = !ctx.ok;
    }
}

// Append BYTES to OUT.
void lib_parquet::AppendBytes(algo::cstring &out, algo::ByteAry &bytes) {
    out << algo::strptr((char*)bytes.ary_elems, ary_N(bytes));
}

// Pack the one-byte booleans VAL into bits, the first in the lowest bit, onto OUT.
static void PackBools(algo::memptr val, algo::ByteAry &out) {
    i64 n = val.n_elems;
    for (i64 i = 0; i < n; i += 8) {
        u8 b = 0;
        for (i64 k = 0; k < 8 && i + k < n; k++) {
            b |= u8((val.elems[i + k] & 1) << k);
        }
        ary_Alloc(out) = b;
    }
}

// Append levels LEV, MAX at most, to page OUT, and return their bytes: none when MAX
// is 0.
static i32 PutLevels(algo::memptr lev, int max, algo::ByteAry &out) {
    i64 at = ary_N(out);
    if (max > 0) {
        lib_parquet::RleEncode(lev, lib_parquet::BitWidth(max), out);
    }
    return i32(ary_N(out) - at);
}

// Write the magic that starts the file (Magic), if nothing is written yet.
void lib_parquet::BeginFile(lib_parquet::FFile &file, algo::cstring &out) {
    if (file.offset == 0) {
        out << lib_parquet::Magic(file);
        file.offset = 4;
    }
}

// Bytes of one PLAIN value of COL in Col.val: the type's width, or the type_length of a
// FIXED_LEN_BYTE_ARRAY; 0 for a BYTE_ARRAY, whose values each have a u32 length.
i32 lib_parquet::ValueWidth(lib_parquet::FFile &file, lib_parquet::Col &col) {
    return col.p_ptype->fixedlen ? node_qFind(file, col.node).elem.type_length : i32(col.p_ptype->width);
}

// Fill Col.valoff with the offset in Col.val of each present value of COL.
static void IndexValues(lib_parquet::FFile &file, lib_parquet::Col &col) {
    i32 width = lib_parquet::ValueWidth(file, col);
    valoff_RemoveAll(col);
    i64 at = 0;
    while (at < ary_N(col.val)) {
        valoff_Alloc(col) = at;
        u32 len = 0;
        if (width == 0) {
            memcpy(&len, col.val.ary_elems + at, 4);
        }
        at += width > 0 ? width : 4 + i64(len);
    }
}

// Return present value I of COL as Col.val holds it, PLAIN: a BYTE_ARRAY with its length.
algo::memptr lib_parquet::ValueAt(lib_parquet::Col &col, i64 i) {
    i64 beg = valoff_qFind(col, i);
    i64 end = i + 1 < valoff_N(col) ? valoff_qFind(col, i + 1) : ary_N(col.val);
    return algo::memptr(col.val.ary_elems + beg, end - beg);
}

// Return present value I of COL with no length: the bytes statistics and bloom filters
// take.
algo::memptr lib_parquet::ValueBody(lib_parquet::FFile &file, lib_parquet::Col &col, i64 i) {
    algo::memptr ret = lib_parquet::ValueAt(col, i);
    return lib_parquet::ValueWidth(file, col) == 0 ? algo::RestFrom(ret, 4) : ret;
}

// Delete every entry of the dictionary index (FDictval).
static void ClearDict() {
    lib_parquet::FDictval *first = lib_parquet::zd_dictval_First();
    while (first) {
        lib_parquet::dictval_Delete(*first);
        first = lib_parquet::zd_dictval_First();
    }
}

// Give COL a dictionary when its type has one: each distinct value, PLAIN, goes to DICT
// once, and Col.dictidx gets the index of each value; NDICT gets the count of distinct
// values.  Return whether the dictionary holds every value within Writeopt.dictmax; past
// it the chunk is PLAIN.  A boolean has no dictionary.  The index starts empty, whatever
// an earlier chunk left in it.
static bool BuildDict(lib_parquet::FFile &file, lib_parquet::Col &col, algo::ByteAry &dict, i64 &ndict) {
    ClearDict();
    dictidx_RemoveAll(col);
    bool ok = !col.p_ptype->bits && file.opt.dictmax > 0;
    for (i64 i = 0; ok && i < valoff_N(col); i++) {
        algo::strptr v = algo::memptr_ToStrptr(lib_parquet::ValueAt(col, i));
        lib_parquet::FDictval *dictval = lib_parquet::ind_dictval_Find(v);
        if (!dictval) {
            dictval = &lib_parquet::dictval_Alloc();
            dictval->val = v;
            dictval->idx = i32(ndict);
            (void)lib_parquet::dictval_XrefMaybe(*dictval);
            ndict++;
            ary_Addary(dict, algo::strptr_ToMemptr(v));
            ok = ary_N(dict) <= file.opt.dictmax;
        }
        dictidx_Alloc(col) = u32(dictval->idx);
    }
    ClearDict();
    return ok;
}

// Throw lib_parquet.page_too_large when BYTES, a size a page header stores as an i32,
// passes INT32_MAX.
static void CheckPageSize(strptr what, i64 bytes) {
    vrfy(bytes <= INT32_MAX, tempstr() << "lib_parquet.page_too_large" << Keyval(what, bytes));
}

// Write the page of header PH, USIZE bytes inflated and PACKED stored, of COL onto OUT,
// with the CRC-32 of the bytes it stores; add its sizes to META, and return its stored
// bytes with the header.  An encrypted column stores the header and the page as modules
// (StoreModule), in place of PACKED, and its page size and CRC are of the page module.
// The header stores each size as an i32: a size past INT32_MAX throws
// lib_parquet.page_too_large before the header takes it.
static i64 PutPage(lib_parquet::FFile &file, lib_parquet::Col &col, parquet::PageHeader &ph, i64 usize, algo::ByteAry &packed, parquet::ColumnMetaData &meta, algo::cstring &out) {
    bool dict = ph.type.value == parquet_PageType_value_DICTIONARY_PAGE;
    CheckPageSize("bytes", usize);
    lib_parquet::StoreModule(file, col, dict ? lib_parquet_Module_value_dictpage : lib_parquet_Module_value_datapage, col.rg, col.npage, packed);
    CheckPageSize("stored", ary_N(packed));
    ph.uncompressed_page_size = i32(usize);
    ph.compressed_page_size = i32(ary_N(packed));
    parquet::crc_Set(ph, i32(algo::CRC32IEEEOf(ary_Getary(packed))));
    algo::ByteAry head;
    parquet::PageHeader_ThriftEncode(ph, head);
    meta.total_uncompressed_size += ary_N(head) + usize;
    lib_parquet::StoreModule(file, col, dict ? lib_parquet_Module_value_dicthead : lib_parquet_Module_value_datahead, col.rg, col.npage, head);
    CheckPageSize("stored", ary_N(head) + ary_N(packed));
    if (!dict) {
        col.npage++;
    }
    lib_parquet::AppendBytes(out, head);
    lib_parquet::AppendBytes(out, packed);
    i64 ret = ary_N(head) + ary_N(packed);
    meta.total_compressed_size += ret;
    file.offset += ret;
    return ret;
}

// Write the dictionary page of META's chunk onto OUT: DICT, the NDICT distinct values,
// PLAIN.
static void WriteDictPage(lib_parquet::FFile &file, lib_parquet::Col &col, algo::ByteAry &dict, i64 ndict, parquet::ColumnMetaData &meta, algo::cstring &out) {
    algo::ByteAry packed;
    lib_parquet::CompressPage(file, ary_Getary(dict), packed);
    parquet::PageHeader ph;
    ph.type.value = parquet_PageType_value_DICTIONARY_PAGE;
    ph.dictionary_page_header.num_values = i32(ndict);
    ph.dictionary_page_header.encoding.value = parquet_Encoding_value_PLAIN;
    parquet::dictionary_page_header_SetPresent(ph);
    parquet::dictionary_page_offset_Set(meta, file.offset);
    (void)PutPage(file, col, ph, ary_N(dict), packed, meta, out);
}

// Write onto OUT one v2 data page of COL: entries E0 to E1, present values V0 to V1, and
// rows ROW0 to ROW1 of the row group.  DICTWIDTH is the bit width of the dictionary
// indices, or 0 for PLAIN values.  The levels come first, uncompressed, with their
// lengths in the header; the codec compresses the values alone.  The page's statistics
// go to its header and count in CHUNK; its location goes to OI, its min and max to CI,
// its sizes to META.  Return whether CI holds a min and max for the page.
static bool WriteDataPage(lib_parquet::FFile &file, lib_parquet::Col &col, i64 e0, i64 e1, i64 v0, i64 v1, int dictwidth, i64 row0, i64 row1, lib_parquet::Pagestat &chunk, parquet::ColumnIndex &ci, parquet::OffsetIndex &oi, parquet::ColumnMetaData &meta, algo::cstring &out) {
    CheckPageSize("entries", e1 - e0);
    lib_parquet::Pagestat page;
    for (i64 v = v0; v < v1; v++) {
        lib_parquet::StatValue(col, page, lib_parquet::ValueBody(file, col, v));
    }
    page.nnull = (e1 - e0) - (v1 - v0);
    lib_parquet::MergeStat(col, chunk, page);
    algo::ByteAry packed;
    parquet::PageHeader ph;
    ph.type.value = parquet_PageType_value_DATA_PAGE_V2;
    parquet::DataPageHeaderV2 &dh = ph.data_page_header_v2;
    dh.repetition_levels_byte_length = PutLevels(algo::memptr(col.rep.ary_elems + e0, e1 - e0), col.maxrep, packed);
    dh.definition_levels_byte_length = PutLevels(algo::memptr(col.def.ary_elems + e0, e1 - e0), col.maxdef, packed);
    i64 vbeg = v0 < valoff_N(col) ? valoff_qFind(col, v0) : ary_N(col.val);
    i64 vend = v1 < valoff_N(col) ? valoff_qFind(col, v1) : ary_N(col.val);
    algo::ByteAry body;
    if (dictwidth > 0) {
        ary_Alloc(body) = u8(dictwidth);
        lib_parquet::HybridEncode(algo::memptr((u8*)(col.dictidx_elems + v0), (v1 - v0) * 4), 4, dictwidth, body);
    } else if (col.p_ptype->bits) {
        PackBools(algo::memptr(col.val.ary_elems + vbeg, vend - vbeg), body);
    } else {
        ary_Addary(body, algo::memptr(col.val.ary_elems + vbeg, vend - vbeg));
    }
    i64 usize = ary_N(packed) + ary_N(body);
    lib_parquet::CompressPage(file, ary_Getary(body), packed);
    dh.num_values = i32(e1 - e0);
    dh.num_nulls = i32(page.nnull);
    dh.num_rows = i32(row1 - row0);
    dh.encoding.value = dictwidth > 0 ? parquet_Encoding_value_RLE_DICTIONARY : parquet_Encoding_value_PLAIN;
    lib_parquet::SetStatistics(col, page, dh.statistics);
    parquet::statistics_SetPresent(dh);
    parquet::data_page_header_v2_SetPresent(ph);
    parquet::PageLocation &loc = parquet::page_locations_Alloc(oi);
    loc.offset = file.offset;
    loc.first_row_index = row0;
    loc.compressed_page_size = i32(PutPage(file, col, ph, usize, packed, meta, out));
    return lib_parquet::IndexPage(col, page, ci);
}

// Fill the SizeStatistics of META from COL: the bytes of its BYTE_ARRAY values with no
// lengths, and the count of each level of a column with levels of that kind, which
// PutLevel counted.
static void SetSizeStatistics(lib_parquet::FFile &file, lib_parquet::Col &col, parquet::ColumnMetaData &meta) {
    parquet::SizeStatistics &ss = meta.size_statistics;
    if (lib_parquet::ValueWidth(file, col) == 0) {
        parquet::unencoded_byte_array_data_bytes_Set(ss, ary_N(col.val) - 4 * valoff_N(col));
    }
    if (col.maxrep > 0) {
        parquet::repetition_level_histogram_Setary(ss, rephist_Getary(col));
        parquet::repetition_level_histogram_SetPresent(ss);
    }
    if (col.maxdef > 0) {
        parquet::definition_level_histogram_Setary(ss, defhist_Getary(col));
        parquet::definition_level_histogram_SetPresent(ss);
    }
    parquet::size_statistics_SetPresent(meta);
}

// Fill the ColumnChunk CC of COL but for its sizes and pages: type, path, codec, entry
// count and encodings.
static void BeginChunk(lib_parquet::FFile &file, lib_parquet::Col &col, bool usedict, parquet::ColumnChunk &cc) {
    parquet::ColumnMetaData &meta = cc.meta_data;
    cc.file_offset = file.offset;
    parquet::meta_data_SetPresent(cc);
    meta.type = node_qFind(file, col.node).elem.type;
    parquet::encodings_Alloc(meta).value = parquet_Encoding_value_PLAIN;
    parquet::encodings_Alloc(meta).value = parquet_Encoding_value_RLE;
    if (usedict) {
        parquet::encodings_Alloc(meta).value = parquet_Encoding_value_RLE_DICTIONARY;
    }
    ind_beg(algo::StringAry_ary_curs,comp,col.path) {
        parquet::path_in_schema_Alloc(meta) = comp;
    }ind_end;
    meta.codec = file.opt.codec;
    meta.num_values = ary_N(col.def);
}

// Return the bits entry E of COL takes in a data page: its levels, LEVELBITS, and its
// value when it has one, value V, as a DICTWIDTH-bit index, a bit or its bytes.
static i64 EntryBits(lib_parquet::Col &col, i64 e, i64 v, int dictwidth, i64 levelbits) {
    i64 ret = levelbits;
    if (col.def.ary_elems[e] == col.maxdef) {
        ret += dictwidth > 0 ? dictwidth : col.p_ptype->bits ? 1 : 8 * i64(lib_parquet::ValueAt(col, v).n_elems);
    }
    return ret;
}

// Write the chunk of COL, column CI of row group RGI of FILE, onto OUT, and add its
// ColumnChunk to RG: a dictionary page when the values fit one, data pages that each
// hold about Writeopt.pagesize bytes of values and end where a row ends, then a bloom
// filter when the column has one.  A page holds at least 1/32767 of the chunk's bits,
// so each page ordinal fits the two bytes of a module AAD: every page but the last
// reaches that size, which caps the chunk at 32768 data pages.  The chunk's page index waits in FFile.chunkindex
// for the footer.  The row group and the page count give the ordinals of the modules of
// an encrypted column.
static void WriteChunk(lib_parquet::FFile &file, lib_parquet::Col &col, i32 ci, i32 rgi, parquet::RowGroup &rg, algo::cstring &out) {
    col.rg = rgi;
    col.npage = 0;
    IndexValues(file, col);
    algo::ByteAry dict;
    i64 ndict = 0;
    bool usedict = BuildDict(file, col, dict, ndict);
    parquet::ColumnChunk &cc = parquet::columns_Alloc(rg);
    parquet::ColumnMetaData &meta = cc.meta_data;
    BeginChunk(file, col, usedict, cc);
    if (usedict) {
        WriteDictPage(file, col, dict, ndict, meta, out);
    }
    meta.data_page_offset = file.offset;
    int dictwidth = usedict ? i32_Max(1, lib_parquet::BitWidth(i32(ndict - 1))) : 0;
    lib_parquet::Pagestat chunk;
    parquet::ColumnIndex colindex;
    parquet::OffsetIndex offindex;
    bool indexok = true;
    i64 n = ary_N(col.def);
    i64 e0 = 0;
    i64 v0 = 0;
    i64 v = 0;
    i64 row = 0;
    i64 row0 = 0;
    i64 bits = 0;
    // each entry stores its levels, so a page of nulls is cut too
    i64 levelbits = lib_parquet::BitWidth(col.maxrep) + lib_parquet::BitWidth(col.maxdef);
    i64 total = 0;
    for (i64 e = 0, w = 0; e < n; e++) {
        total += EntryBits(col, e, w, dictwidth, levelbits);
        w += col.def.ary_elems[e] == col.maxdef;
    }
    i64 pagebits = i64_Max(8 * file.opt.pagesize, (total + INT16_MAX - 1) / INT16_MAX);
    for (i64 e = 0; e < n; e++) {
        bool rowstart = col.rep.ary_elems[e] == 0;
        if (e > e0 && rowstart && bits >= pagebits) {
            indexok = WriteDataPage(file, col, e0, e, v0, v, dictwidth, row0, row, chunk, colindex, offindex, meta, out) && indexok;
            e0 = e;
            v0 = v;
            row0 = row;
            bits = 0;
        }
        row += rowstart;
        bits += EntryBits(col, e, v, dictwidth, levelbits);
        v += col.def.ary_elems[e] == col.maxdef;
    }
    indexok = WriteDataPage(file, col, e0, n, v0, v, dictwidth, row0, row, chunk, colindex, offindex, meta, out) && indexok;
    lib_parquet::SetStatistics(col, chunk, meta.statistics);
    parquet::statistics_SetPresent(meta);
    SetSizeStatistics(file, col, meta);
    if (col.bloom) {
        lib_parquet::WriteBloom(file, col, usedict ? ndict : valoff_N(col), meta, out);
    }
    lib_parquet::Chunkindex &idx = chunkindex_Alloc(file);
    idx.rg = rgi;
    idx.col = ci;
    if (indexok) {
        lib_parquet::SetBoundaryOrder(col, colindex);
        parquet::ColumnIndex_ThriftEncode(colindex, idx.colindex);
    }
    parquet::OffsetIndex_ThriftEncode(offindex, idx.offindex);
}

// Write the levels and values the columns of FILE hold, NROW rows, onto OUT as a row
// group (WriteChunk), and add its RowGroup to the footer.  A page over 2 GiB has no
// size a page header holds: a row of that size refuses.
void lib_parquet::WritePages(lib_parquet::FFile &file, i64 nrow, algo::cstring &out) {
    lib_parquet::BeginFile(file, out);
    i32 rgi = i32(parquet::row_groups_N(file.meta));
    parquet::RowGroup &rg = parquet::row_groups_Alloc(file.meta);
    parquet::file_offset_Set(rg, file.offset);
    i64 csize = 0;
    ind_beg(lib_parquet::file_col_curs, col, file) {
        WriteChunk(file, col, i32(col_rowid_Get(file, col)), rgi, rg, out);
        parquet::ColumnMetaData &meta = parquet::columns_qLast(rg).meta_data;
        rg.total_byte_size += meta.total_uncompressed_size;
        csize += meta.total_compressed_size;
    }ind_end;
    parquet::total_compressed_size_Set(rg, csize);
    if (rgi <= INT16_MAX) {
        parquet::ordinal_Set(rg, i16(rgi));
    }
    if (lib_parquet::sorting_N(file.opt) > 0) {
        parquet::sorting_columns_Setary(rg, lib_parquet::sorting_Getary(file.opt));
        parquet::sorting_columns_SetPresent(rg);
    }
    rg.num_rows = nrow;
    file.meta.num_rows += nrow;
}

// Empty the levels and values of every column of FILE, and set its count of buffered
// rows (FFile.nrow) to 0.
void lib_parquet::ClearCols(lib_parquet::FFile &file) {
    ind_beg(lib_parquet::file_col_curs, col, file) {
        ary_RemoveAll(col.def);
        ary_RemoveAll(col.rep);
        ary_RemoveAll(col.val);
        valoff_RemoveAll(col);
        dictidx_RemoveAll(col);
        algo::Fill(rephist_Getary(col), i64(0));
        algo::Fill(defhist_Getary(col), i64(0));
    }ind_end;
    file.nrow = 0;
}

// Mark where the next row starts in each column of FILE, so CutRow can take it back,
// and start the count of its bytes (FFile.rowbyte) at zero.
void lib_parquet::MarkRow(lib_parquet::FFile &file) {
    ind_beg(lib_parquet::file_col_curs, col, file) {
        col.rowlev = ary_N(col.def);
        col.rowval = ary_N(col.val);
    }ind_end;
    file.rowbyte = 0;
}

// Cut each column of FILE back to the mark of MarkRow, taking out a row that failed.
void lib_parquet::CutRow(lib_parquet::FFile &file) {
    ind_beg(lib_parquet::file_col_curs, col, file) {
        while (ary_N(col.def) > col.rowlev) {
            rephist_qFind(col, ary_qLast(col.rep))--;
            defhist_qFind(col, ary_qLast(col.def))--;
            ary_RemoveLast(col.def);
            ary_RemoveLast(col.rep);
        }
        while (ary_N(col.val) > col.rowval) {
            ary_RemoveLast(col.val);
        }
    }ind_end;
}
