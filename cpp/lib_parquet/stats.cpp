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
// Source: cpp/lib_parquet/stats.cpp -- Statistics, sort orders and the page index of the writer
//
// The writer gives each data page and each column chunk statistics: the null count, and
// the min and max of the values by the sort order of the column's type.
// - A row of serdedb.pqorder names each sort order, and its hook compares two PLAIN
//   values (pqorder_<pqorder>_cmp).  serdedb.pqavtype gives the order of each Avro leaf type.
// - An order with no min and max (serdedb.pqorder.minmax) gives none.  A float order
//   (a half, float or double) skips NaN, and writes a zero min as -0 and a zero max as +0.
// - A min or max over kMaxStatBytes is left out, and so is the column index of its chunk.
// - The column index lists the min, max and null count of each page of a chunk, and
//   whether the pages go up or down; the offset index lists where each page is.

#include "include/algo.h"
#include "include/lib_parquet.h"
#include <math.h>

// Most bytes of a min or a max the writer writes.
static const i64 kMaxStatBytes = 4096;

// Return -1 when LESS, 1 when MORE, else 0.
static i32 Sign(bool less, bool more) {
    return less ? -1 : more ? 1 : 0;
}

// No order: every value equal.
void lib_parquet::pqorder_none_cmp(lib_parquet::Cmpctx &ctx) {
    ctx.ret = 0;
}

// A signed little-endian integer of four or eight bytes.
void lib_parquet::pqorder_sint_cmp(lib_parquet::Cmpctx &ctx) {
    i64 a = 0;
    i64 b = 0;
    if (ctx.a.n_elems == 4) {
        i32 a4 = 0;
        i32 b4 = 0;
        memcpy(&a4, ctx.a.elems, 4);
        memcpy(&b4, ctx.b.elems, 4);
        a = a4;
        b = b4;
    } else {
        memcpy(&a, ctx.a.elems, 8);
        memcpy(&b, ctx.b.elems, 8);
    }
    ctx.ret = Sign(a < b, a > b);
}

// An unsigned little-endian integer of one, four or eight bytes.
void lib_parquet::pqorder_uint_cmp(lib_parquet::Cmpctx &ctx) {
    u64 a = 0;
    u64 b = 0;
    memcpy(&a, ctx.a.elems, ctx.a.n_elems);
    memcpy(&b, ctx.b.elems, ctx.b.n_elems);
    ctx.ret = Sign(a < b, a > b);
}

// Return the half, the float or the double of the two, four or eight bytes of V.
static double RealOf(algo::memptr v) {
    double ret = 0;
    algo::memptr half = v;
    if (v.n_elems == 2) {
        (void)algo::DecodeLEF16(half, ret);
    } else if (v.n_elems == 4) {
        float f = 0;
        memcpy(&f, v.elems, 4);
        ret = f;
    } else {
        memcpy(&ret, v.elems, 8);
    }
    return ret;
}

// An IEEE 754 half, float or double; the caller keeps NaN out.
void lib_parquet::pqorder_real_cmp(lib_parquet::Cmpctx &ctx) {
    double a = RealOf(ctx.a);
    double b = RealOf(ctx.b);
    ctx.ret = Sign(a < b, a > b);
}

// Unsigned bytes, first to last; a prefix sorts first.
void lib_parquet::pqorder_bytes_cmp(lib_parquet::Cmpctx &ctx) {
    i64 n = i64_Min(ctx.a.n_elems, ctx.b.n_elems);
    int c = n > 0 ? memcmp(ctx.a.elems, ctx.b.elems, n) : 0;
    ctx.ret = c != 0 ? Sign(c < 0, c > 0) : Sign(ctx.a.n_elems < ctx.b.n_elems, ctx.a.n_elems > ctx.b.n_elems);
}

// Signed big-endian bytes of one length: the first byte is signed, the rest unsigned.
void lib_parquet::pqorder_bigint_cmp(lib_parquet::Cmpctx &ctx) {
    bool both = ctx.a.n_elems > 0 && ctx.a.n_elems == ctx.b.n_elems;
    i8 a0 = both ? i8(ctx.a.elems[0]) : 0;
    i8 b0 = both ? i8(ctx.b.elems[0]) : 0;
    int c = both && ctx.a.n_elems > 1 ? memcmp(ctx.a.elems + 1, ctx.b.elems + 1, ctx.a.n_elems - 1) : 0;
    if (!both) {
        ctx.ret = Sign(ctx.a.n_elems < ctx.b.n_elems, ctx.a.n_elems > ctx.b.n_elems);
    } else if (a0 != b0) {
        ctx.ret = Sign(a0 < b0, a0 > b0);
    } else {
        ctx.ret = Sign(c < 0, c > 0);
    }
}

// Return how A compares to B by ORDER: below 0, 0 or above 0 (pqorder_<pqorder>_cmp).
i32 lib_parquet::Compare(lib_parquet::FPqorder &order, algo::memptr a, algo::memptr b) {
    lib_parquet::Cmpctx ctx;
    ctx.a = a;
    ctx.b = b;
    lib_parquet::cmp_Call(order, ctx);
    return ctx.ret;
}

// Whether V, of a column of ORDER, takes part in min and max: an order that defines one,
// and a value that is no NaN.
static bool RankedQ(lib_parquet::FPqorder &order, algo::memptr v) {
    return order.minmax && !(order.nan && isnan(RealOf(v)));
}

// Count V, a present value of COL, PLAIN with no length, in STAT.
void lib_parquet::StatValue(lib_parquet::Col &col, lib_parquet::Pagestat &stat, algo::memptr v) {
    lib_parquet::FPqorder &order = *col.p_order;
    stat.nval++;
    if (!RankedQ(order, v)) {
        // no min or max holds it
    } else if (!stat.hasminmax) {
        stat.min = v;
        stat.max = v;
        stat.hasminmax = true;
    } else {
        if (lib_parquet::Compare(order, v, stat.min) < 0) {
            stat.min = v;
        }
        if (lib_parquet::Compare(order, v, stat.max) > 0) {
            stat.max = v;
        }
    }
}

// Count in STAT the values that FROM, the statistics of a page of COL, counted: STAT then
// holds what StatValue of each value of FROM would give, with no second comparison of
// each value.
void lib_parquet::MergeStat(lib_parquet::Col &col, lib_parquet::Pagestat &stat, lib_parquet::Pagestat &from) {
    lib_parquet::FPqorder &order = *col.p_order;
    stat.nval += from.nval;
    stat.nnull += from.nnull;
    if (!from.hasminmax) {
        // no min or max to count
    } else if (!stat.hasminmax) {
        stat.min = from.min;
        stat.max = from.max;
        stat.hasminmax = true;
    } else {
        if (lib_parquet::Compare(order, from.min, stat.min) < 0) {
            stat.min = from.min;
        }
        if (lib_parquet::Compare(order, from.max, stat.max) > 0) {
            stat.max = from.max;
        }
    }
}

// Whether the min and max of STAT go to the file: they hold, and each fits kMaxStatBytes.
bool lib_parquet::MinMaxQ(lib_parquet::Pagestat &stat) {
    return stat.hasminmax && i64(stat.min.n_elems) <= kMaxStatBytes && i64(stat.max.n_elems) <= kMaxStatBytes;
}

// Set OUT to V, a min (MIN) or a max of a column of ORDER.  A float order writes a zero
// min as -0 and a zero max as +0, so a reader that skips by them keeps either zero.
static void PutBound(lib_parquet::FPqorder &order, algo::memptr v, bool min, algo::ByteAry &out) {
    ary_RemoveAll(out);
    ary_Addary(out, v);
    u16 hz = min ? 0x8000 : 0;
    if (order.nan && RealOf(v) == 0 && v.n_elems == 2) {
        memcpy(out.ary_elems, &hz, 2);
    } else if (order.nan && RealOf(v) == 0 && v.n_elems == 4) {
        float z = min ? -0.0f : 0.0f;
        memcpy(out.ary_elems, &z, 4);
    } else if (order.nan && RealOf(v) == 0) {
        double z = min ? -0.0 : 0.0;
        memcpy(out.ary_elems, &z, 8);
    }
}

// Fill STATS from STAT of COL: the null count, and the min and max that MinMaxQ lets
// through, exact.
void lib_parquet::SetStatistics(lib_parquet::Col &col, lib_parquet::Pagestat &stat, parquet::Statistics &stats) {
    parquet::null_count_Set(stats, stat.nnull);
    if (lib_parquet::MinMaxQ(stat)) {
        PutBound(*col.p_order, stat.min, true, stats.min_value);
        PutBound(*col.p_order, stat.max, false, stats.max_value);
        parquet::min_value_SetPresent(stats);
        parquet::max_value_SetPresent(stats);
        parquet::is_min_value_exact_Set(stats, true);
        parquet::is_max_value_exact_Set(stats, true);
    }
}

// Add to CI the page whose statistics are STAT; return whether the page has the min and
// max a column index needs: a page of nulls needs none.
bool lib_parquet::IndexPage(lib_parquet::Col &col, lib_parquet::Pagestat &stat, parquet::ColumnIndex &ci) {
    bool nullpage = stat.nval == 0;
    bool ok = nullpage || lib_parquet::MinMaxQ(stat);
    parquet::null_pages_Alloc(ci) = nullpage;
    algo::ByteAry &min = parquet::min_values_Alloc(ci);
    algo::ByteAry &max = parquet::max_values_Alloc(ci);
    if (!nullpage && ok) {
        PutBound(*col.p_order, stat.min, true, min);
        PutBound(*col.p_order, stat.max, false, max);
    }
    parquet::null_counts_Alloc(ci) = stat.nnull;
    parquet::null_counts_SetPresent(ci);
    return ok;
}

// Set the boundary order of CI, every page of which is in it: ascending when the min and
// the max of each page with values are at least those of the page before, descending
// when at most, else unordered.  One page or none is ascending.
void lib_parquet::SetBoundaryOrder(lib_parquet::Col &col, parquet::ColumnIndex &ci) {
    bool up = true;
    bool down = true;
    i64 prev = -1;
    for (i64 i = 0; i < parquet::null_pages_N(ci); i++) {
        if (!parquet::null_pages_qFind(ci, i) && prev >= 0) {
            i32 cmin = lib_parquet::Compare(*col.p_order, ary_Getary(parquet::min_values_qFind(ci, prev)), ary_Getary(parquet::min_values_qFind(ci, i)));
            i32 cmax = lib_parquet::Compare(*col.p_order, ary_Getary(parquet::max_values_qFind(ci, prev)), ary_Getary(parquet::max_values_qFind(ci, i)));
            up = up && cmin <= 0 && cmax <= 0;
            down = down && cmin >= 0 && cmax >= 0;
        }
        if (!parquet::null_pages_qFind(ci, i)) {
            prev = i;
        }
    }
    ci.boundary_order.value = up ? parquet_BoundaryOrder_value_ASCENDING
        : down ? parquet_BoundaryOrder_value_DESCENDING
        : parquet_BoundaryOrder_value_UNORDERED;
}

// Write the page index of every chunk FILE holds onto OUT, before the footer: each
// ColumnIndex, then each OffsetIndex, and point each ColumnChunk of the footer at its
// own.  A chunk with no ColumnIndex (a page with no min or max) points at none.
void lib_parquet::WritePageIndex(lib_parquet::FFile &file, algo::cstring &out) {
    for (int pass = 0; pass < 2; pass++) {
        ind_beg(lib_parquet::file_chunkindex_curs, idx, file) {
            parquet::ColumnChunk &cc = parquet::columns_qFind(parquet::row_groups_qFind(file.meta, idx.rg), idx.col);
            algo::ByteAry &bytes = pass == 0 ? idx.colindex : idx.offindex;
            if (ary_N(bytes) > 0) {
                u8 module = pass == 0 ? lib_parquet_Module_value_colindex : lib_parquet_Module_value_offindex;
                lib_parquet::StoreModule(file, lib_parquet::col_qFind(file, idx.col), module, idx.rg, 0, bytes);
            }
            if (pass == 0 && ary_N(bytes) > 0) {
                parquet::column_index_offset_Set(cc, file.offset);
                parquet::column_index_length_Set(cc, i32(ary_N(bytes)));
            } else if (pass == 1) {
                parquet::offset_index_offset_Set(cc, file.offset);
                parquet::offset_index_length_Set(cc, i32(ary_N(bytes)));
            }
            lib_parquet::AppendBytes(out, bytes);
            file.offset += ary_N(bytes);
        }ind_end;
    }
}
