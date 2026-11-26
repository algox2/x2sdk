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
// Target: lib_otlp (lib) -- OTLP records of x2gw's route read as OTLP JSON: headers, JSON or protobuf, gzip
// Exceptions: yes
// Source: cpp/lib_otlp/pb.cpp
//
// The OTLP/HTTP protobuf batch, an ExportTraceServiceRequest or an ExportLogsServiceRequest,
// read as its OTLP JSON (https://opentelemetry.io/docs/specs/otlp/#json-protobuf-encoding), so
// a protobuf batch takes the one path a JSON batch takes (RelayBatch).  Most OTLP clients send
// protobuf: the Go and Java SDKs, the Collector, telemetrygen, and Claude Code when told to.
// - The reader writes JSON as it reads each message, by the field numbers of
//   opentelemetry/proto/trace/v1/trace.proto, logs/v1/logs.proto, common/v1 and resource/v1; a
//   field of another number, or of a number it knows with another wire type, is skipped, so a
//   span that lacks a required field fails in RelayBatch as a JSON span would.
// - The two signals share their nesting: a request holds resources (field 1), a resource its
//   resource (1) and scopes (2), a scope its scope (1) and items (2), spans or log records.
// - Ids (bytes) become lowercase hex, a 64-bit integer or time a decimal string, an enum
//   its number, bytesValue base64, a double that is no finite number "NaN", "Infinity"
//   or "-Infinity", as the JSON mapping writes them.
// - An AnyValue nests through arrayValue and kvlistValue; past AnyDepthMax levels the
//   batch fails, so a hostile batch costs bounded stack.
// - A protobuf field of 2 bytes can become 20 or more bytes of JSON, so each list the
//   reader builds (attributes, array values, events, links, items, scopes, resources), and
//   every message, value, scope, resource and request after each field it reads, stops the
//   batch past JsonMax bytes: a small gzip post cannot grow into a JSON text of many times
//   its size.  A string or bytes field passing StringMax, or an id past 64 bytes, refuses the
//   batch before its JSON is written, and a message joins its attributes, events and links
//   only when the join stays within JsonMax.  A scope or resource joins its whole list, which
//   its own check holds near JsonMax, so each buffer stays a few bytes over twice JsonMax at
//   most.  At most eight buffers are live at once (the item list a span writes into, its
//   attributes, events, links, status and their join, and the scope and resource lists), so
//   the reader holds under about 16 times JsonMax, 256 MiB, and returns a list of at most
//   JsonMax inside its wrapper of a few bytes.

#include "include/algo.h"
#include "include/lib_otlp.h"
#include "include/lib_pb.h"
#include "include/lib_pb.inl.h"
#include "include/lib_json.h"

// Levels of AnyValue that one attribute value may nest
static const int AnyDepthMax = 8;

// Return the most bytes of JSON one list of a batch may take: lib_otlp::BatchMax.
static i64 JsonMax() {
    return lib_otlp::BatchMax();
}

// Append the bytes of B to OUT as a JSON string of lowercase hex.
static void PutHexString(algo::memptr b, cstring &out) {
    out << '"';
    frep_(i, elems_N(b)) {
        out << "0123456789abcdef"[b[i] >> 4] << "0123456789abcdef"[b[i] & 15];
    }
    out << '"';
}

// Append to OUT the separator LS gives, then "NAME":.
static void PutName(cstring &out, algo::ListSep &ls, strptr name) {
    out << ls << '"' << name << "\":";
}

// Return the most bytes one string field may take before its escapes: an eighth of
// JsonMax, 2 MiB, so its JSON, at most 6 times as long, stays under JsonMax.
static i64 StringMax() {
    return JsonMax() / 8;
}

// Append to OUT the field NAME whose value is the length-delimited string the tag at the
// head of BUF begins; return false when it does not decode or passes StringMax.
static bool PutStringField(cstring &out, algo::ListSep &ls, strptr name, algo::memptr &buf) {
    cstring value;
    bool ok = lib_pb::DecodeString(buf, value) && ch_N(value) <= StringMax();
    if (ok) {
        PutName(out, ls, name);
        lib_json::JsonSerializeString(value, out);
    }
    return ok;
}

// Append to OUT the field NAME whose value is the 64-bit fixed number at the head of BUF,
// as a decimal string; return false when it does not decode.
static bool PutFixed64Field(cstring &out, algo::ListSep &ls, strptr name, algo::memptr &buf) {
    u64 value = 0;
    bool ok = lib_pb::DecodeFixed64(buf, value);
    if (ok) {
        PutName(out, ls, name);
        out << '"' << value << '"';
    }
    return ok;
}

// Append to OUT the field NAME whose value is the varint at the head of BUF, as a number;
// return false when it does not decode.
static bool PutVarintField(cstring &out, algo::ListSep &ls, strptr name, algo::memptr &buf) {
    u64 value = 0;
    bool ok = lib_pb::DecodeVarintU64(buf, value);
    if (ok) {
        PutName(out, ls, name);
        out << value;
    }
    return ok;
}

// Append to OUT the field NAME whose value is the id (bytes) at the head of BUF, as hex;
// return false when it does not decode or takes over 64 bytes (an OTLP id takes 8 or 16).
static bool PutIdField(cstring &out, algo::ListSep &ls, strptr name, algo::memptr &buf) {
    algo::memptr value;
    bool ok = lib_pb::DecodeSubmsg(buf, value) && elems_N(value) <= 64;
    if (ok) {
        PutName(out, ls, name);
        PutHexString(value, out);
    }
    return ok;
}

// Append to OUT the field NAME whose value is the 32-bit fixed number at the head of BUF;
// return false when it does not decode.
static bool PutFixed32Field(cstring &out, algo::ListSep &ls, strptr name, algo::memptr &buf) {
    u32 value = 0;
    bool ok = lib_pb::DecodeFixed32(buf, value);
    if (ok) {
        PutName(out, ls, name);
        out << value;
    }
    return ok;
}

// Append to OUT the double D as OTLP JSON writes it.
static void PutDouble(double d, cstring &out) {
    if (d != d) {
        out << "\"NaN\"";
    } else if (d > 1.7976931348623157e308) {
        out << "\"Infinity\"";
    } else if (d < -1.7976931348623157e308) {
        out << "\"-Infinity\"";
    } else {
        // 17 significant digits read back to the same double
        char buf[32];
        snprintf(buf, sizeof(buf), "%.17g", d);
        out << buf;
    }
}

// Mark the field FLD of a message seen in SEEN, and return false when it was seen already
// and is a single field (REPEATED false).  Protobuf takes the last value of a single field
// that the wire repeats, and OTLP JSON holds one key per field, so a reader refuses such a
// message; no exporter sends one.  Fields past 63 go unmarked.
static bool MarkFieldMaybe(u64 &seen, u32 fld, bool repeated) {
    bool ok = repeated || fld > 63 || (seen & (u64(1) << fld)) == 0;
    seen |= fld <= 63 ? u64(1) << fld : 0;
    return ok;
}

// Append to OUT the AnyValue BUF holds (it and KeyValueJson call each other, and DEPTH
// bounds them), as {"stringValue":...} and its siblings, DEPTH
// levels below the attribute; return false for a value that does not decode, or one
// nested past AnyDepthMax.
bool lib_otlp::AnyValueJson(algo::memptr buf, cstring &out, int depth) {
    bool ok = depth < AnyDepthMax;
    u64 seen = 0;
    algo::ListSep ls(",");
    out << "{";
    while (ok && elems_N(buf) > 0) {
        u32 fld = 0;
        u8 wt = 0;
        ok = lib_pb::DecodeTag(buf, fld, wt);
        ok = ok && MarkFieldMaybe(seen, fld, fld > 7);
        if (!ok) {
        } else if (fld == 1 && wt == 2) {
            ok = PutStringField(out, ls, "stringValue", buf);
        } else if (fld == 2 && wt == 0) {
            u64 value = 0;
            ok = lib_pb::DecodeVarintU64(buf, value);
            PutName(out, ls, "boolValue");
            out << (value ? "true" : "false");
        } else if (fld == 3 && wt == 0) {
            i64 value = 0;
            ok = lib_pb::DecodeVarintI64(buf, value);
            PutName(out, ls, "intValue");
            out << '"' << value << '"';
        } else if (fld == 4 && wt == 1) {
            double value = 0;
            ok = lib_pb::DecodeDouble(buf, value);
            PutName(out, ls, "doubleValue");
            PutDouble(value, out);
        } else if ((fld == 5 || fld == 6) && wt == 2) {
            // ArrayValue {values: repeated AnyValue} and KeyValueList {values: repeated KeyValue}
            algo::memptr list;
            ok = lib_pb::DecodeSubmsg(buf, list);
            PutName(out, ls, fld == 5 ? "arrayValue" : "kvlistValue");
            out << "{\"values\":[";
            algo::ListSep ls_value(",");
            while (ok && elems_N(list) > 0) {
                u32 vfld = 0;
                u8 vwt = 0;
                algo::memptr value;
                ok = lib_pb::DecodeTag(list, vfld, vwt);
                if (ok && vfld == 1 && vwt == 2) {
                    ok = lib_pb::DecodeSubmsg(list, value);
                    out << ls_value;
                    ok = ok && (fld == 5 ? lib_otlp::AnyValueJson(value, out, depth + 1) : lib_otlp::KeyValueJson(value, out, depth + 1));
                    ok = ok && ch_N(out) <= JsonMax();
                } else if (ok) {
                    ok = lib_pb::SkipField(list, vwt);
                }
            }
            out << "]}";
        } else if (fld == 7 && wt == 2) {
            algo::memptr value;
            ok = lib_pb::DecodeSubmsg(buf, value) && elems_N(value) <= StringMax();
            if (ok) {
                PutName(out, ls, "bytesValue");
                out << '"';
                algo::strptr_PrintBase64(algo::memptr_ToStrptr(value), out);
                out << '"';
            }
        } else {
            ok = lib_pb::SkipField(buf, wt);
        }
        ok = ok && ch_N(out) <= JsonMax();
    }
    out << "}";
    return ok;
}

// Append to OUT the KeyValue BUF holds, as {"key":...,"value":{...}}, DEPTH levels below
// the attribute; return false when it does not decode.
bool lib_otlp::KeyValueJson(algo::memptr buf, cstring &out, int depth) {
    bool ok = true;
    u64 seen = 0;
    algo::ListSep ls(",");
    out << "{";
    while (ok && elems_N(buf) > 0) {
        u32 fld = 0;
        u8 wt = 0;
        algo::memptr value;
        ok = lib_pb::DecodeTag(buf, fld, wt);
        ok = ok && MarkFieldMaybe(seen, fld, fld > 2);
        if (!ok) {
        } else if (fld == 1 && wt == 2) {
            ok = PutStringField(out, ls, "key", buf);
        } else if (fld == 2 && wt == 2) {
            ok = lib_pb::DecodeSubmsg(buf, value);
            PutName(out, ls, "value");
            ok = ok && lib_otlp::AnyValueJson(value, out, depth);
        } else {
            ok = lib_pb::SkipField(buf, wt);
        }
        ok = ok && ch_N(out) <= JsonMax();
    }
    out << "}";
    return ok;
}

// Append to LIST, with a comma after its first element, the KeyValue at the head of BUF;
// return false when it does not decode.
static bool AddKeyValue(cstring &list, algo::memptr &buf) {
    algo::memptr value;
    bool ok = lib_pb::DecodeSubmsg(buf, value);
    list << (ch_N(list) ? "," : "");
    return ok && lib_otlp::KeyValueJson(value, list, 0);
}

// Append to OUT the field NAME, the JSON array LIST, unless LIST is empty.
static void PutList(cstring &out, algo::ListSep &ls, strptr name, strptr list) {
    if (elems_N(list) > 0) {
        PutName(out, ls, name);
        out << "[" << list << "]";
    }
}

// Append to OUT the message BUF holds, an attribute owner: Resource, InstrumentationScope,
// Span.Event, Span.Link or LogRecord, by the field numbers FIELDS gives as name:number:kind,
// where kind is s (string), a (repeated KeyValue), u (varint), f (fixed64), x (fixed32), i
// (id) or v (AnyValue), then the fields EXTRA holds, written already.  Return false when a
// field does not decode.
static bool MessageJson(algo::memptr buf, cstring &out, strptr fields, strptr extra) {
    bool ok = true;
    u64 seen = 0;
    algo::ListSep ls(",");
    cstring attrs;
    tempstr attrname;
    out << "{";
    while (ok && elems_N(buf) > 0) {
        u32 fld = 0;
        u8 wt = 0;
        ok = lib_pb::DecodeTag(buf, fld, wt);
        bool done = !ok;
        ind_beg(algo::Sep_curs, spec, fields, ' ') {
            strptr name = algo::Pathcomp(spec, ":LL");
            u32 num = algo::ParseU32(algo::Pathcomp(spec, ":LR:LL"), 0);
            strptr kind = algo::Pathcomp(spec, ":RR");
            if (!done && num == fld) {
                done = true;
                ok = kind == "a" || MarkFieldMaybe(seen, fld, false);
                if (!ok) {
                } else if (kind == "s" && wt == 2) {
                    ok = PutStringField(out, ls, name, buf);
                } else if (kind == "a" && wt == 2) {
                    attrname = name;
                    ok = AddKeyValue(attrs, buf) && ch_N(attrs) <= JsonMax();
                } else if (kind == "u" && wt == 0) {
                    ok = PutVarintField(out, ls, name, buf);
                } else if (kind == "f" && wt == 1) {
                    ok = PutFixed64Field(out, ls, name, buf);
                } else if (kind == "x" && wt == 5) {
                    ok = PutFixed32Field(out, ls, name, buf);
                } else if (kind == "i" && wt == 2) {
                    ok = PutIdField(out, ls, name, buf);
                } else if (kind == "v" && wt == 2) {
                    algo::memptr value;
                    ok = lib_pb::DecodeSubmsg(buf, value);
                    PutName(out, ls, name);
                    ok = ok && lib_otlp::AnyValueJson(value, out, 0);
                } else {
                    ok = lib_pb::SkipField(buf, wt);
                }
            }
        }ind_end;
        if (!done) {
            ok = lib_pb::SkipField(buf, wt);
        }
        ok = ok && ch_N(out) <= JsonMax();
    }
    // the join is judged before it is made, so OUT never passes JsonMax by a list
    ok = ok && ch_N(out) + ch_N(attrs) + elems_N(extra) <= JsonMax();
    if (ok) {
        PutList(out, ls, attrname, attrs);
    }
    if (ok && elems_N(extra) > 0) {
        out << ls << extra;
    }
    out << "}";
    return ok;
}

// Field numbers of the attribute owners (MessageJson), by trace.proto, logs.proto,
// common.proto and resource.proto.
static const char *ResourceFields = "attributes:1:a droppedAttributesCount:2:u";
static const char *ScopeFields = "name:1:s version:2:s attributes:3:a droppedAttributesCount:4:u";
static const char *EventFields = "timeUnixNano:1:f name:2:s attributes:3:a droppedAttributesCount:4:u";
static const char *LinkFields = "traceId:1:i spanId:2:i traceState:3:s attributes:4:a droppedAttributesCount:5:u flags:6:x";
static const char *StatusFields = "message:2:s code:3:u";
static const char *SpanFields = "traceId:1:i spanId:2:i traceState:3:s parentSpanId:4:i name:5:s kind:6:u"
    " startTimeUnixNano:7:f endTimeUnixNano:8:f attributes:9:a droppedAttributesCount:10:u"
    " droppedEventsCount:12:u droppedLinksCount:14:u flags:16:x";
static const char *LogFields = "timeUnixNano:1:f severityNumber:2:u severityText:3:s body:5:v attributes:6:a"
    " droppedAttributesCount:7:u flags:8:x traceId:9:i spanId:10:i observedTimeUnixNano:11:f eventName:12:s";

// Append to LIST, with a comma after its first element, the message at the head of BUF
// by FIELDS (MessageJson); return false when it does not decode.
static bool AddMessage(cstring &list, algo::memptr &buf, strptr fields) {
    algo::memptr value;
    bool ok = lib_pb::DecodeSubmsg(buf, value);
    list << (ch_N(list) ? "," : "");
    return ok && MessageJson(value, list, fields, "");
}

// Append to OUT the Span BUF holds: its events (11), links (13) and status (15), read
// first, then its scalar fields and attributes by SpanFields with those three after them.
// Return false when a field does not decode.
static bool SpanJson(algo::memptr buf, cstring &out) {
    bool ok = true;
    cstring events;
    cstring links;
    cstring status;
    algo::memptr rest(buf);
    while (ok && elems_N(rest) > 0) {
        u32 fld = 0;
        u8 wt = 0;
        ok = lib_pb::DecodeTag(rest, fld, wt);
        if (!ok) {
        } else if (fld == 11 && wt == 2) {
            ok = AddMessage(events, rest, EventFields) && ch_N(events) <= JsonMax();
        } else if (fld == 13 && wt == 2) {
            ok = AddMessage(links, rest, LinkFields) && ch_N(links) <= JsonMax();
        } else if (fld == 15 && wt == 2) {
            ch_RemoveAll(status);
            ok = AddMessage(status, rest, StatusFields);
        } else {
            ok = lib_pb::SkipField(rest, wt);
        }
    }
    cstring extra;
    algo::ListSep ls(",");
    ok = ok && ch_N(events) + ch_N(links) + ch_N(status) <= JsonMax();
    if (ok) {
        PutList(extra, ls, "events", events);
        PutList(extra, ls, "links", links);
    }
    if (ok && ch_N(status) > 0) {
        PutName(extra, ls, "status");
        extra << status;
    }
    return ok && MessageJson(buf, out, SpanFields, extra);
}

// Append to OUT the item at the head of BUF, a Span, or a LogRecord when LOGS is true; return
// false when it does not decode.
static bool ItemJson(algo::memptr &buf, cstring &out, bool logs) {
    algo::memptr value;
    bool ok = lib_pb::DecodeSubmsg(buf, value);
    out << (ch_N(out) ? "," : "");
    return ok && (logs ? MessageJson(value, out, LogFields, "") : SpanJson(value, out));
}

// Append to OUT the ScopeSpans, or the ScopeLogs when LOGS is true, that BUF holds: scope (1),
// spans or logRecords (2), schemaUrl (3).
static bool ScopeJson(algo::memptr buf, cstring &out, bool logs) {
    bool ok = true;
    u64 seen = 0;
    algo::ListSep ls(",");
    cstring items;
    out << "{";
    while (ok && elems_N(buf) > 0) {
        u32 fld = 0;
        u8 wt = 0;
        algo::memptr value;
        ok = lib_pb::DecodeTag(buf, fld, wt);
        ok = ok && MarkFieldMaybe(seen, fld, fld != 1 && fld != 3);
        if (!ok) {
        } else if (fld == 1 && wt == 2) {
            ok = lib_pb::DecodeSubmsg(buf, value);
            PutName(out, ls, "scope");
            ok = ok && MessageJson(value, out, ScopeFields, "");
        } else if (fld == 2 && wt == 2) {
            ok = ItemJson(buf, items, logs) && ch_N(items) <= JsonMax();
        } else if (fld == 3 && wt == 2) {
            ok = PutStringField(out, ls, "schemaUrl", buf);
        } else {
            ok = lib_pb::SkipField(buf, wt);
        }
        ok = ok && ch_N(out) <= JsonMax();
    }
    if (ok) {
        PutList(out, ls, logs ? "logRecords" : "spans", items);
    }
    out << "}";
    return ok;
}

// Append to OUT the ResourceSpans, or the ResourceLogs when LOGS is true, that BUF holds:
// resource (1), scopeSpans or scopeLogs (2), schemaUrl (3).
static bool ResourceJson(algo::memptr buf, cstring &out, bool logs) {
    bool ok = true;
    u64 seen = 0;
    algo::ListSep ls(",");
    cstring scopes;
    out << "{";
    while (ok && elems_N(buf) > 0) {
        u32 fld = 0;
        u8 wt = 0;
        algo::memptr value;
        ok = lib_pb::DecodeTag(buf, fld, wt);
        ok = ok && MarkFieldMaybe(seen, fld, fld != 1 && fld != 3);
        if (!ok) {
        } else if (fld == 1 && wt == 2) {
            ok = lib_pb::DecodeSubmsg(buf, value);
            PutName(out, ls, "resource");
            ok = ok && MessageJson(value, out, ResourceFields, "");
        } else if (fld == 2 && wt == 2) {
            ok = lib_pb::DecodeSubmsg(buf, value);
            scopes << (ch_N(scopes) ? "," : "");
            ok = ok && ScopeJson(value, scopes, logs) && ch_N(scopes) <= JsonMax();
        } else if (fld == 3 && wt == 2) {
            ok = PutStringField(out, ls, "schemaUrl", buf);
        } else {
            ok = lib_pb::SkipField(buf, wt);
        }
        ok = ok && ch_N(out) <= JsonMax();
    }
    if (ok) {
        PutList(out, ls, logs ? "scopeLogs" : "scopeSpans", scopes);
    }
    out << "}";
    return ok;
}

// Replace OUT with the OTLP JSON of PB, an ExportTraceServiceRequest, or an
// ExportLogsServiceRequest when LOGS is true, whose field 1 is each resource.  Return false for
// a batch that does not decode whole, nests an attribute value past AnyDepthMax, or builds a
// list past JsonMax; OUT then holds no batch to relay.
bool lib_otlp::PbufToJson(algo::memptr pb, bool logs, cstring &out) {
    bool ok = true;
    cstring list;
    while (ok && elems_N(pb) > 0) {
        u32 fld = 0;
        u8 wt = 0;
        algo::memptr value;
        ok = lib_pb::DecodeTag(pb, fld, wt);
        if (!ok) {
        } else if (fld == 1 && wt == 2) {
            ok = lib_pb::DecodeSubmsg(pb, value);
            list << (ch_N(list) ? "," : "");
            ok = ok && ResourceJson(value, list, logs) && ch_N(list) <= JsonMax();
        } else {
            ok = lib_pb::SkipField(pb, wt);
        }
        ok = ok && ch_N(list) <= JsonMax();
    }
    ch_RemoveAll(out);
    if (ok) {
        out << "{\"" << (logs ? "resourceLogs" : "resourceSpans") << "\":[" << list << "]}";
    }
    return ok;
}
