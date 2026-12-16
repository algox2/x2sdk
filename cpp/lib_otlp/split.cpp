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
// Target: lib_otlp (lib) -- OTLP records of x2gw's route decoded into typed export requests: headers, JSON or protobuf, gzip
// Exceptions: yes
// Source: cpp/lib_otlp/split.cpp -- split an export request into requests of a bounded size
//
// Every OTLP export request nests the same way on the wire: the request's field 1 is each
// resource; a resource holds the resource (1), its scopes (2) and a schemaUrl (3); a scope
// holds the scope (1), its items (2: spans, log records or metrics) and a schemaUrl (3).
// The split copies each resource and scope without its list, and packs whole items under
// those copies into requests of at most the limit, in input order.  An item that alone
// passes the limit is rejected and counted, except a metric: its data points (field 1 of its
// gauge, sum, histogram, exponential histogram or summary) go one level deeper, under copies
// of the metric, and each data point that alone passes the limit is counted, the
// rejectedDataPoints of the metrics answer.  A resource or scope with no items is kept when
// a request holds it; one larger than the limit holds no item to count, and is dropped.
// The requests together take at most lib_otlp::BatchMax, since each copies its resource and
// scope and a small item under a large resource would multiply the export.  An item is copied
// as sent; a metric's data and data points are copied as sent too.
// The split checks the wire of each level it can walk into for some limit, whatever an item's
// size, as lib_prom does: the request, each resource, scope and metric, and each metric's data,
// whose data points it lists, so a malformed metric refuses whether or not it splits.  A level
// fails when a field does not decode or a field the split lists (a resource, scope, item, data
// or data point) is not length-delimited; Split.error names the offset.  The split reads each
// level once (lib_pb::SplitFields), into the fields it copies and the list it deals out; it
// walks into no item but a metric, and reads a span only for its trace id.
//
// A trace export the caller asks to group (Split.bytrace) goes trace by trace: each request holds
// the spans of one trace, under copies of their resources and scopes, and carries the trace id
// as its key, so a keyed index of the stream finds every record of a trace.  The spans of one export group first, in lib_otlp's
// split tables, since a sender interleaves the spans of many traces.

#include "include/algo.h"
#include "include/lib_otlp.h"
#include "include/lib_pb.h"
#include "include/lib_pb.inl.h"

// Return the bytes a group of N body bytes takes as a field numbered below 16 (a resource,
// scope, item or metric data field): a tag byte, the length prefix and the body.
static i64 GroupBytes(i64 n) {
    return lib_pb::LenFieldBytes(1, n);
}

// Set SPLIT.error, unless an earlier failure set it, to the failure of FIELDS, the fields of
// MSG, a message of the request that WHAT names, at its offset in the request.
static void SplitError(lib_otlp::Split &split, algo::memptr msg, lib_pb::Fields &fields, algo::strptr what) {
    if (ch_N(split.error) == 0) {
        i64 offset = msg.elems - split.pb.elems + fields.bad;
        split.error = tempstr() << "lib_otlp.bad_export" << Keyval("offset", offset)
                                << Keyval("comment", tempstr() << "a field of " << what << " does not decode");
    }
}

// Read MSG, a message of the request that WHAT names, into FIELDS: list its fields in LIST,
// which must be length-delimited, and copy the others (lib_pb::SplitFields).  Return false,
// with SPLIT.error, when it does not decode.
static bool SplitLevel(lib_otlp::Split &split, algo::memptr msg, u64 list, lib_pb::Fields &fields, algo::strptr what) {
    bool ok = lib_pb::SplitFields(msg, list, list, fields);
    if (!ok) {
        SplitError(split, msg, fields, what);
    }
    return ok;
}

// Return the bytes SPLIT's current request, or a fresh one when FRESH is true, takes with
// ITEMBYTE more bytes in its scope, or in its resource when SCOPE is false.
static i64 SplitNeed(lib_otlp::Split &split, i64 itembyte, bool scope, bool fresh) {
    bool ropen = split.ropen && !fresh;
    bool sopen = split.sopen && !fresh;
    i64 rbyte = ropen ? ary_N(split.rbody) : ary_N(split.res.hdr);
    i64 sbyte = sopen ? ary_N(split.sbody) : ary_N(split.scope.hdr);
    i64 inner = scope ? GroupBytes(sbyte + itembyte) : itembyte;
    return (fresh ? 0 : ary_N(split.chunk)) + GroupBytes(rbyte + inner);
}

// Close SPLIT's open scope into its resource, then, when RESOURCE is true, its open resource
// into the request being packed.
static void SplitClose(lib_otlp::Split &split, bool resource) {
    if (split.sopen) {
        lib_pb::EncodeTag(split.rbody, 2, 2);
        lib_pb::EncodeBytes(split.rbody, ary_Getary(split.sbody));
        split.sopen = false;
    }
    if (resource && split.ropen) {
        lib_pb::EncodeTag(split.chunk, 1, 2);
        lib_pb::EncodeBytes(split.chunk, ary_Getary(split.rbody));
        split.ropen = false;
    }
}

// Close SPLIT's current request and append it to SPLIT.out as a length-delimited value, and
// its key, SPLIT.key, to SPLIT.outkey.
static void SplitFlush(lib_otlp::Split &split) {
    SplitClose(split, true);
    if (ary_N(split.chunk) > 0) {
        lib_pb::EncodeBytes(split.out, ary_Getary(split.chunk));
        lib_pb::EncodeBytes(split.outkey, algo::strptr_ToMemptr(split.key));
        ary_RemoveAll(split.chunk);
    }
}

// Open SPLIT's resource in its current request, and its scope too when SCOPE is true.
static void SplitOpen(lib_otlp::Split &split, bool scope) {
    if (!split.ropen) {
        split.rbody = split.res.hdr;
        split.ropen = true;
    }
    if (scope && !split.sopen) {
        split.sbody = split.scope.hdr;
        split.sopen = true;
    }
}

// Make room in SPLIT for ITEMBYTE more bytes under its scope, or its resource when SCOPE is
// false: when a fresh request holds them, flush the current request if it does not, and open
// the groups.  Return false, changing nothing, when no request holds them.
static bool SplitRoom(lib_otlp::Split &split, i64 itembyte, bool scope) {
    bool ok = SplitNeed(split, itembyte, scope, true) <= split.limit;
    if (ok && SplitNeed(split, itembyte, scope, false) > split.limit) {
        SplitFlush(split);
    }
    if (ok) {
        SplitOpen(split, scope);
    }
    return ok;
}

// Add ITEM to SPLIT under its current scope; an item no request holds is counted rejected.
// Return false when the requests pass lib_otlp::BatchMax.
static bool SplitAdd(lib_otlp::Split &split, algo::aryptr<u8> item) {
    if (SplitRoom(split, GroupBytes(elems_N(item)), true)) {
        lib_pb::EncodeTag(split.sbody, 2, 2);
        lib_pb::EncodeBytes(split.sbody, item);
    } else {
        split.nreject++;
    }
    return ary_N(split.out) <= lib_otlp::BatchMax();
}

// Return true when a fresh request of SPLIT holds a piece of its metric in hand: the metric's
// fields but its data (SPLIT.metric.hdr), then its data field of DBYTE body bytes.
static bool SplitPieceQ(lib_otlp::Split &split, i64 dbyte) {
    return SplitNeed(split, GroupBytes(ary_N(split.metric.hdr) + GroupBytes(dbyte)), true, true) <= split.limit;
}

// Add to SPLIT the data points of its metric in hand, whose data field is DATAFLD, as pieces:
// metrics that each copy its fields and its data's fields and hold as many of its data points
// as fit.  A data point that fits no piece alone is counted rejected and copied nowhere, so
// every piece lands in SPLIT.out and the BatchMax cap bounds the work.  Return false when the
// requests pass lib_otlp::BatchMax.
static bool SplitPoints(lib_otlp::Split &split, u32 datafld) {
    bool ok = true;
    algo::ByteAry sub;
    i64 dbyte = 0;
    i64 dstart = -1;
    ind_beg(lib_pb::Fields_list_curs, point, split.data) if (ok) {
        i64 add = elems_N(point.field);
        if (!SplitPieceQ(split, ary_N(split.data.hdr) + add)) {
            split.nreject++;
        } else {
            if (dstart >= 0 && !SplitPieceQ(split, dbyte + add)) {
                lib_pb::EndSubmsg(sub, dstart);
                ok = SplitAdd(split, ary_Getary(sub));
                dstart = -1;
            }
            if (dstart < 0) {
                sub = split.metric.hdr;
                lib_pb::EncodeTag(sub, datafld, 2);
                dstart = lib_pb::BeginSubmsg(sub);
                ary_Addary(sub, ary_Getary(split.data.hdr));
                dbyte = ary_N(split.data.hdr);
            }
            ary_Addary(sub, point.field);
            dbyte += add;
        }
    }ind_end;
    if (ok && dstart >= 0) {
        lib_pb::EndSubmsg(sub, dstart);
        ok = SplitAdd(split, ary_Getary(sub));
    }
    return ok;
}

// Add METRIC to SPLIT: whole when a fresh request holds it or it holds no data points, else as
// pieces that deal out its data points (SplitPoints).  Read the metric and its data field (gauge
// 5, sum 7, histogram 9, exponential histogram 10 or summary 11; the last one, as protobuf reads
// a oneof) once each, whatever the metric's size.  Return false when either does not decode,
// with SPLIT.error, or the requests pass lib_otlp::BatchMax.
static bool SplitMetric(lib_otlp::Split &split, algo::memptr metric) {
    u64 datafld = lib_pb::FieldBit(5) | lib_pb::FieldBit(7) | lib_pb::FieldBit(9) | lib_pb::FieldBit(10) | lib_pb::FieldBit(11);
    bool whole = SplitNeed(split, GroupBytes(elems_N(metric)), true, true) <= split.limit;
    bool ok = SplitLevel(split, metric, datafld, split.metric, "a metric");
    lib_pb::Field *data = ok && split.metric.nlist > 0 ? &split.metric.last : NULL;
    if (data) {
        ok = SplitLevel(split, data->body, lib_pb::FieldBit(1), split.data, "the data of a metric");
    }
    whole = whole || !data || split.data.nlist == 0;
    if (ok && !whole) {
        ok = SplitPoints(split, data->fld);
    }
    if (ok && whole) {
        ok = SplitAdd(split, metric);
    }
    return ok;
}

// Add to SPLIT the scope SCOPE of its current resource with each of its items, metrics when
// METRICS is true; return false when it does not decode.
static bool SplitScope(lib_otlp::Split &split, algo::memptr scope, bool metrics) {
    SplitClose(split, false);
    bool ok = SplitLevel(split, scope, lib_pb::FieldBit(2), split.scope, "a scope");
    ind_beg(lib_pb::Fields_list_curs, item, split.scope) if (ok) {
        ok = metrics ? SplitMetric(split, item.body) : SplitAdd(split, item.body);
    }ind_end;
    if (ok && split.scope.nlist == 0) {
        SplitRoom(split, 0, true);
    }
    return ok;
}

// Add to SPLIT the resource RESOURCE with each of its scopes; return false when it does not
// decode.
static bool SplitResource(lib_otlp::Split &split, algo::memptr resource, bool metrics) {
    SplitClose(split, true);
    ary_RemoveAll(split.scope.hdr);
    bool ok = SplitLevel(split, resource, lib_pb::FieldBit(2), split.res, "a resource");
    ind_beg(lib_pb::Fields_list_curs, scope, split.res) if (ok) {
        ok = SplitScope(split, scope.body, metrics);
    }ind_end;
    if (ok && split.res.nlist == 0) {
        SplitRoom(split, 0, false);
    }
    return ok;
}

// Return the trace id of SPAN, an otlppb.Span on the wire (field 1), as 32 lowercase hex
// digits, the form OTLP JSON gives it; empty when SPAN holds no 16-byte id or does not decode.
static tempstr SpanTraceKey(algo::memptr span) {
    tempstr ret;
    bool ok = true;
    bool found = false;
    lib_pb::Field field;
    while (ok && !found && elems_N(span) > 0) {
        ok = lib_pb::NextField(span, field);
        found = ok && field.fld == 1 && field.wt == 2;
        algo::memptr id = field.body;
        if (found && elems_N(id) == 16) {
            for (int i = 0; i < 16; i++) {
                ret << "0123456789abcdef"[id.elems[i] >> 4] << "0123456789abcdef"[id.elems[i] & 15];
            }
        }
    }
    return ret;
}

// Record ITEM, a span of SCOPE, under its trace (SpanTraceKey), which joins the traces in the
// order the export first names each, and charge its rows to SPLIT.ncollect.
static void SplitCollectSpan(lib_otlp::Split &split, lib_otlp::FSplitscope &scope, algo::memptr item) {
    tempstr key(SpanTraceKey(item));
    lib_otlp::FSplittrace *trace = lib_otlp::ind_splittrace_Find(key);
    if (!trace) {
        trace = &lib_otlp::splittrace_Alloc();
        trace->key = key;
        vrfy_(lib_otlp::splittrace_XrefMaybe(*trace));
        split.ncollect += i64(sizeof(lib_otlp::FSplittrace)) + ch_N(key);
    }
    split.ncollect += i64(sizeof(lib_otlp::FSplitspan));
    lib_otlp::FSplitspan &span = lib_otlp::splitspan_Alloc();
    span.item = item;
    span.p_splittrace = trace;
    span.p_splitscope = &scope;
    vrfy_(lib_otlp::splitspan_XrefMaybe(span));
}

// Record each span of SCOPE, a scope of the resource numbered RESOURCE whose fields but its
// scopes are RHDR, with a copy of the resource and scope, charged to SPLIT.ncollect; return
// false when it does not decode, or the grouping passes lib_otlp::BatchMax, since an export of
// many scopes under one large resource would hold a copy of the resource per scope.  A scope
// with no span holds nothing of any trace, and joins the empty ones (zd_splitempty).
static bool SplitCollectScope(lib_otlp::Split &split, algo::memptr scope, i32 resource, algo::ByteAry &rhdr) {
    lib_otlp::FSplitscope &fscope = lib_otlp::splitscope_Alloc();
    fscope.resource = resource;
    fscope.rhdr = rhdr;
    vrfy_(lib_otlp::splitscope_XrefMaybe(fscope));
    bool ok = SplitLevel(split, scope, lib_pb::FieldBit(2), split.scope, "a scope");
    fscope.shdr = split.scope.hdr;
    split.ncollect += i64(sizeof(lib_otlp::FSplitscope)) + ary_N(fscope.rhdr) + ary_N(fscope.shdr);
    ok = ok && split.ncollect <= lib_otlp::BatchMax();
    ind_beg(lib_pb::Fields_list_curs, item, split.scope) if (ok) {
        SplitCollectSpan(split, fscope, item.body);
        ok = split.ncollect <= lib_otlp::BatchMax();
    }ind_end;
    if (ok && split.scope.nlist == 0) {
        lib_otlp::zd_splitempty_Insert(fscope);
    }
    return ok;
}

// Record each span of RESOURCE, the resource numbered NUM of a trace export, charged to
// SPLIT.ncollect; return false when it does not decode or the grouping passes
// lib_otlp::BatchMax.  A resource with no scope joins the empty ones (zd_splitempty).
static bool SplitCollectResource(lib_otlp::Split &split, algo::memptr resource, i32 num) {
    bool ok = SplitLevel(split, resource, lib_pb::FieldBit(2), split.res, "a resource");
    ind_beg(lib_pb::Fields_list_curs, scope, split.res) if (ok) {
        ok = SplitCollectScope(split, scope.body, num, split.res.hdr);
    }ind_end;
    if (ok && split.res.nlist == 0) {
        lib_otlp::FSplitscope &fres = lib_otlp::splitscope_Alloc();
        fres.resource = num;
        fres.rhdr = split.res.hdr;
        fres.noscope = true;
        vrfy_(lib_otlp::splitscope_XrefMaybe(fres));
        split.ncollect += i64(sizeof(lib_otlp::FSplitscope)) + ary_N(fres.rhdr);
        ok = split.ncollect <= lib_otlp::BatchMax();
        lib_otlp::zd_splitempty_Insert(fres);
    }
    return ok;
}

// Pack the recorded spans into SPLIT trace by trace, in the order the export first names each,
// a trace's spans in export order under copies of their resource and scope, so each request
// holds the spans of one trace and carries its key.  The scopes and resources with no span
// (zd_splitempty) follow, keyed by none, as SplitScope and SplitResource keep an empty one, so
// every resource and scope of the export reaches the stream.  Return false when the requests
// pass lib_otlp::BatchMax.
static bool SplitTraces(lib_otlp::Split &split) {
    bool ok = true;
    ind_beg(lib_otlp::_db_zd_splittrace_curs, trace, lib_otlp::_db) if (ok) {
        SplitFlush(split);
        split.key = trace.key;
        lib_otlp::FSplitscope *cur = NULL;
        ind_beg(lib_otlp::splittrace_zd_splitspan_curs, span, trace) if (ok) {
            if (span.p_splitscope != cur) {
                SplitClose(split, !cur || cur->resource != span.p_splitscope->resource);
                split.res.hdr = span.p_splitscope->rhdr;
                split.scope.hdr = span.p_splitscope->shdr;
                cur = span.p_splitscope;
            }
            ok = SplitAdd(split, span.item);
        }ind_end;
    }ind_end;
    if (split.key != "" && !lib_otlp::zd_splitempty_EmptyQ()) {
        SplitFlush(split);
        split.key = "";
    }
    lib_otlp::FSplitscope *cur = NULL;
    ind_beg(lib_otlp::_db_zd_splitempty_curs, empty, lib_otlp::_db) {
        SplitClose(split, !cur || cur->resource != empty.resource || empty.noscope);
        split.res.hdr = empty.rhdr;
        split.scope.hdr = empty.shdr;
        SplitRoom(split, 0, !empty.noscope);
        cur = &empty;
    }ind_end;
    return ok && ary_N(split.out) <= lib_otlp::BatchMax();
}

// Return true when a split of an export of SIGNAL with BYTRACE (Split.bytrace) keys its
// requests: a trace export grouped by trace; a caller that keys gives up a key's room first.
bool lib_otlp::SplitKeysQ(lib_otlp::FOtlpsignal &signal, bool bytrace) {
    return bytrace && signal.otlpsignal == "traces";
}

// Split PB, the export request of SIGNAL, a row of x2db.otlpsignal, into SPLIT.out: requests
// of at most SPLIT.limit bytes, each a length-delimited value, which together hold every item
// of PB that fits one, a metric's data points split across copies of the metric; count each
// item (data point of a metric) that does not in SPLIT.nreject.  SPLIT.outkey holds each
// request's key.  With SPLIT.bytrace, a trace export's requests each hold the spans of one
// trace, keyed by its trace id (SpanTraceKey), the traces in the order the export first names
// each; any other export's requests hold its items in order, keyed by none.  Return false, with
// SPLIT.error, when a level of PB the split reads does not decode (lib_otlp.bad_export), whatever
// an item's size, or the requests pass lib_otlp::BatchMax (lib_otlp.batch_max); SPLIT.out then
// holds no complete split.
// Grouping costs a hash per span and a copy of each resource's and scope's fields per scope.
bool lib_otlp::SplitRequest(algo::memptr pb, lib_otlp::FOtlpsignal &signal, lib_otlp::Split &split) {
    bool metrics = signal.otlpsignal == "metrics";
    bool traces = SplitKeysQ(signal, split.bytrace);
    split.pb = pb;
    split.error = "";
    i32 nresource = 0;
    bool ok = SplitLevel(split, pb, lib_pb::FieldBit(1), split.req, "the export request");
    ind_beg(lib_pb::Fields_list_curs, resource, split.req) if (ok) {
        ok = traces ? SplitCollectResource(split, resource.body, nresource) : SplitResource(split, resource.body, metrics);
        nresource++;
    }ind_end;
    if (traces) {
        ok = ok && SplitTraces(split);
        lib_otlp::splitspan_RemoveAll();
        lib_otlp::splittrace_RemoveAll();
        lib_otlp::splitscope_RemoveAll();
    }
    SplitFlush(split);
    ok = ok && ary_N(split.out) <= lib_otlp::BatchMax();
    if (!ok && ch_N(split.error) == 0) {
        split.error = tempstr() << "lib_otlp.batch_max" << Keyval("batch_max", lib_otlp::BatchMax())
                                << Keyval("comment", "the requests pass BatchMax");
    }
    return ok;
}
