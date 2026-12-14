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
// Target: otlptraf (exe) -- OTLP load sender: send synthetic or replayed OTLP batches over HTTP or Kafka at a set rate
// Exceptions: yes
// Source: cpp/otlptraf/kafka.cpp
//
// The kafka framing, x2db.otlpframing:kafka: each export becomes Kafka records in the
// layout the OpenTelemetry Collector's kafka exporter writes, produced to the brokers.
// - Layout, all rows: the -partition row of x2db.otlpkafkapart names a unit of
//   x2db.otlpkafkaunit, whose split hook cuts the export's protobuf into parts (whole,
//   one per trace, one per resource) and keys each.  The split reads the wire bytes and
//   copies them: every signal's request nests resources, scopes and items the same way.
//   The -encoding row of x2db.otlpkafkaenc turns each part into one record value.  A part's topic is the
//   -topic_from_metadata_key header, else its first resource's -topic_from_attribute
//   string, else -topic, else the signal's kafkatopic.  Headers: -record_headers, then
//   otelcol.signal under -signal_header, then the -include_metadata_keys headers.
// - Records: each record goes to the batch of the partition -hasher or -partitioner picks;
//   broker.cpp connects to the brokers and sends the batches.
// - Cost per record: the topic is a hash lookup, the partition an index into its topic,
//   and the partition's batch and its leader's pending list are reached by pointer;
//   least_backup alone scans the topic.

#include "include/algo.h"
#include "include/otlptraf.h"
#include "include/lib_kapicli.h"
#include "include/gen/otlppb_gen.h"
#include "include/gen/otlppb_gen.inl.h"
#include "include/lib_otlp.h"
#include "include/lib_pb.h"
#include "include/lib_pb.inl.h"
#include <algorithm>
#include <cmath>
#include <vector>



// Append the uvarint length of TEXT, then TEXT, to BUF.
static void HashLenPrefixed(algo::ByteAry &buf, algo::memptr text) {
    lib_pb::EncodeVarintU32(buf, u32(text.n_elems));
    ary_Addary(buf, text);
}

// Append the 8 little-endian bytes of VALUE to BUF.
static void HashU64(algo::ByteAry &buf, u64 value) {
    u64 le = htole64(value);
    ary_Addary(buf, algo::memptr((u8*)&le, 8));
}

// Return true when KeyValue A sorts before B by key bytes, as Go's strings.Compare does.
static bool HashKeyLess(otlppb::KeyValue *a, otlppb::KeyValue *b) {
    int n = i32_Min(ch_N(a->key), ch_N(b->key));
    int cmp = memcmp(a->key.ch_elems, b->key.ch_elems, n);
    return cmp < 0 || (cmp == 0 && ch_N(a->key) < ch_N(b->key));
}

// Append to BUF the hash input of the map ATTRS of N pairs: each pair, sorted by key, as
// 0xf4, its key length-prefixed, then its value (HashValue).
// cpp.recursion: a map nests at most lib_otlp's AnyValue depth bound, which the decoder holds.
void otlptraf::HashAttrs(algo::ByteAry &buf, otlppb::KeyValue *attrs, int n) {
    std::vector<otlppb::KeyValue*> sorted;
    frep_(i, n) {
        sorted.push_back(attrs + i);
    }
    std::sort(sorted.begin(), sorted.end(), HashKeyLess);
    frep_(i, n) {
        otlppb::KeyValue &kv = *sorted[i];
        ary_Alloc(buf) = 0xf4;
        HashLenPrefixed(buf, strptr_ToMemptr(kv.key));
        otlptraf::HashValue(buf, kv.value, otlppb::value_PresentQ(kv));
    }
}

// Append to BUF the hash input of the value V, PRESENT when the pair holds one: a type
// byte (0xf5 empty .. 0xff) and the value, as xhash's writeValueHash writes it.
void otlptraf::HashValue(algo::ByteAry &buf, otlppb::AnyValue &v, bool present) {
    if (present && otlppb::string_value_PresentQ(v)) {
        ary_Alloc(buf) = 0xf7;
        HashLenPrefixed(buf, strptr_ToMemptr(v.string_value));
    } else if (present && otlppb::bool_value_PresentQ(v)) {
        ary_Alloc(buf) = v.bool_value ? 0xf8 : 0xf9;
    } else if (present && otlppb::int_value_PresentQ(v)) {
        ary_Alloc(buf) = 0xfa;
        HashU64(buf, u64(v.int_value));
    } else if (present && otlppb::double_value_PresentQ(v)) {
        u64 bits;
        memcpy(&bits, &v.double_value, 8);
        ary_Alloc(buf) = 0xfb;
        HashU64(buf, bits);
    } else if (present && otlppb::kvlist_value_PresentQ(v)) {
        ary_Alloc(buf) = 0xfc;
        otlptraf::HashAttrs(buf, v.kvlist_value.values_elems, otlppb::values_N(v.kvlist_value));
        ary_Alloc(buf) = 0xfd;
    } else if (present && otlppb::array_value_PresentQ(v)) {
        ary_Alloc(buf) = 0xfe;
        ind_beg(otlppb::ArrayValue_values_curs, elem, v.array_value) {
            otlptraf::HashValue(buf, elem, true);
        }ind_end;
        ary_Alloc(buf) = 0xff;
    } else if (present && otlppb::bytes_value_PresentQ(v)) {
        ary_Alloc(buf) = 0xf6;
        HashLenPrefixed(buf, ary_Getary(v.bytes_value));
    } else {
        ary_Alloc(buf) = 0xf5;
    }
}

// Set OUT to xhash.MapHash of the N resource attributes ATTRS: 16 zero bytes for an empty
// map, else XXH64 of the hash input, then XXH64 of the input and one more byte 0xf3,
// each little-endian.
static void MapHash(otlppb::KeyValue *attrs, int n, algo::cstring &out) {
    u64 sum[2] = {0, 0};
    if (n > 0) {
        algo::ByteAry buf;
        otlptraf::HashAttrs(buf, attrs, n);
        sum[0] = htole64(algo::Xxh64(ary_Getary(buf), 0));
        ary_Alloc(buf) = 0xf3;
        sum[1] = htole64(algo::Xxh64(ary_Getary(buf), 0));
    }
    out = strptr((char*)sum, 16);
}


// Read the next field of MSG: set FLD to its number, BODY to its bytes when it is
// length-delimited (else empty), and RAW to the whole field, tag included.  Return false
// at the end of MSG.  A field that does not decode stops the run.
static bool NextField(algo::memptr &msg, u32 &fld, algo::memptr &body, algo::memptr &raw) {
    bool more = elems_N(msg) > 0;
    if (more) {
        u8 *start = msg.elems;
        u8 wt = 0;
        bool ok = lib_pb::DecodeTag(msg, fld, wt);
        body = algo::memptr();
        ok = ok && (wt == 2 ? lib_pb::DecodeSubmsg(msg, body) : lib_pb::SkipField(msg, wt));
        vrfy(ok, "otlptraf: an export does not decode as protobuf");
        raw = algo::memptr(start, msg.elems - start);
    }
    return more;
}

// Append to OUT field FLD holding BODY: the tag, the length and the bytes.
static void AddGroup(algo::ByteAry &out, u32 fld, algo::memptr body) {
    lib_pb::EncodeTag(out, fld, 2);
    lib_pb::EncodeVarintU32(out, u32(elems_N(body)));
    ary_Addary(out, body);
}

// Append to OUT the fields of MSG, a resource or a scope, other than field 2, its list.
static void AddGroupHdr(algo::memptr msg, algo::ByteAry &out) {
    u32 fld = 0;
    algo::memptr body, raw;
    while (NextField(msg, fld, body, raw)) {
        if (fld != 2) {
            ary_Addary(out, raw);
        }
    }
}

// Set BODY to the next field WANT of MSG, a length-delimited one, and skip the fields
// before it; return false at the end of MSG.
static bool NextGroup(algo::memptr &msg, u32 want, algo::memptr &body) {
    bool found = false;
    u32 fld = 0;
    algo::memptr raw;
    while (!found && NextField(msg, fld, body, raw)) {
        found = fld == want;
    }
    return found;
}

// Read RES, the Resource of the first resource of PART.value; return false when the part
// holds no resource.  An export request of each signal holds its resources in field 1, and
// a resource holds its Resource in field 1.
static bool FirstResource(otlptraf::Kafkapart &part, otlppb::Resource &res) {
    algo::memptr req = ary_Getary(part.value);
    algo::memptr group, field;
    bool ret = NextGroup(req, 1, group);
    if (ret && NextGroup(group, 1, field)) {
        vrfy(otlppb::Resource_PbufDecode(field, res), "otlptraf: a resource does not decode");
    }
    return ret;
}

// Return a new part of the export WHOLE splits, with WHOLE's export and setting.
static otlptraf::Kafkapart &NewPart(otlptraf::Kafkapart &whole) {
    otlptraf::Kafkapart &part = otlptraf::kpart_Alloc();
    part.p_export = whole.p_export;
    part.p_otlpkafkapart = whole.p_otlpkafkapart;
    return part;
}

// Return the trace part of trace id TRACEID, made by the first item of the trace: a new
// part of WHOLE with no items, keyed by the id's hex when the id is not empty.
static otlptraf::FTracepart &TracePart(algo::memptr traceid, otlptraf::Kafkapart &whole) {
    strptr id((char*)traceid.elems, traceid.n_elems);
    otlptraf::FTracepart *tp = otlptraf::ind_tracepart_Find(id);
    if (!tp) {
        tp = &otlptraf::tracepart_Alloc();
        tp->traceid = id;
        tp->i_part = u32(otlptraf::kpart_N());
        vrfy_(otlptraf::tracepart_XrefMaybe(*tp));
        otlptraf::Kafkapart &part = NewPart(whole);
        if (elems_N(traceid) > 0) {
            algo::memptr_PrintHex(traceid, part.key);
            part.haskey = true;
        }
    }
    return *tp;
}

// Write the items of TP into the request of its part.  A resource and a scope open when
// an item's differs from the item before it, or at each item when SCOPERUN is false; each
// copies its fields but its list.
static void WriteTracePart(otlptraf::FTracepart &tp, bool scoperun) {
    algo::ByteAry &out = otlptraf::kpart_qFind(tp.i_part).value;
    u8 *res = NULL;
    u8 *scope = NULL;
    i64 res_start = -1;
    i64 scope_start = -1;
    ind_beg(otlptraf::tracepart_traceitem_curs, ti, tp) {
        bool newres = !scoperun || ti.res.elems != res;
        bool newscope = newres || ti.scope.elems != scope;
        if (newscope && scope_start >= 0) {
            lib_pb::EndSubmsg(out, scope_start);
        }
        if (newres && res_start >= 0) {
            lib_pb::EndSubmsg(out, res_start);
        }
        if (newres) {
            lib_pb::EncodeTag(out, 1, 2);
            res_start = lib_pb::BeginSubmsg(out);
            AddGroupHdr(ti.res, out);
            res = ti.res.elems;
        }
        if (newscope) {
            lib_pb::EncodeTag(out, 2, 2);
            scope_start = lib_pb::BeginSubmsg(out);
            AddGroupHdr(ti.scope, out);
            scope = ti.scope.elems;
        }
        AddGroup(out, 2, ti.item);
    }ind_end;
    if (scope_start >= 0) {
        lib_pb::EndSubmsg(out, scope_start);
        lib_pb::EndSubmsg(out, res_start);
    }
}

// Split WHOLE into one part per trace id: the field of each item that the setting's field
// row names.  Every signal nests the same way: a request holds resources in field 1, a
// resource holds scopes in field 2, and a scope holds items in field 2.  The walk records
// each item with its resource and scope on its trace part; WriteTracePart writes each part.
static void SplitByTrace(otlptraf::Kafkapart &whole) {
    otlptraf::FOtlpkafkapart &setting = *whole.p_otlpkafkapart;
    otlptraf::FFpbuf *fpbuf = otlptraf::ind_fpbuf_Find(setting.field);
    vrfy(fpbuf, tempstr() << "otlptraf: the trace id field of the partition setting is no protobuf field"
         << Keyval("otlpkafkapart", setting.otlpkafkapart) << Keyval("field", setting.field));
    algo::memptr req = whole.pb;
    algo::memptr res, scope, item, traceid;
    while (NextGroup(req, 1, res)) {
        algo::memptr scopes = res;
        while (NextGroup(scopes, 2, scope)) {
            algo::memptr items = scope;
            while (NextGroup(items, 2, item)) {
                algo::memptr fields = item;
                traceid = algo::memptr();
                (void)NextGroup(fields, fpbuf->field_number, traceid);
                otlptraf::Traceitem &ti = otlptraf::traceitem_Alloc(TracePart(traceid, whole));
                ti.res = res;
                ti.scope = scope;
                ti.item = item;
            }
        }
    }
    ind_beg(otlptraf::_db_tracepart_curs, tp, otlptraf::_db) {
        WriteTracePart(tp, setting.scoperun);
    }ind_end;
}

// Add to FDb.kpart one part per resource of WHOLE, each keyed by the Collector's hash of
// its resource attributes when KEYED.
static void SplitByResource(otlptraf::Kafkapart &whole, bool keyed) {
    algo::memptr req = whole.pb;
    algo::memptr res;
    while (NextGroup(req, 1, res)) {
        otlptraf::Kafkapart &part = NewPart(whole);
        AddGroup(part.value, 1, res);
        otlppb::Resource attrs;
        if (keyed && FirstResource(part, attrs)) {
            MapHash(attrs.attributes_elems, otlppb::attributes_N(attrs), part.key);
            part.haskey = true;
        }
    }
}

// Return the -topic_from_attribute string of the first resource of PART, or empty.
static tempstr AttrTopic(otlptraf::Kafkapart &part) {
    tempstr ret;
    otlppb::Resource res;
    if (FirstResource(part, res)) {
        ind_beg(otlppb::Resource_attributes_curs, kv, res) {
            if (ch_N(ret) == 0 && kv.key == otlptraf::_db.cmdline.topic_from_attribute && otlppb::string_value_PresentQ(kv.value)) {
                ret = kv.value.string_value;
            }
        }ind_end;
    }
    return ret;
}

// Keep the whole export as one part, or under -topic_from_attribute split it into one
// part per resource with no key (unit export).
void otlptraf::otlpkafkaunit_export__split(otlptraf::Kafkapart &whole) {
    if (otlptraf::_db.cmdline.topic_from_attribute != "") {
        SplitByResource(whole, false);
    } else {
        ary_Addary(NewPart(whole).value, whole.pb);
    }
}

// Split the export into one part per resource, keyed by its attributes (unit resource).
void otlptraf::otlpkafkaunit_resource_split(otlptraf::Kafkapart &whole) {
    SplitByResource(whole, true);
}

// Split the export into one part per trace id (unit trace).
void otlptraf::otlpkafkaunit_trace_split(otlptraf::Kafkapart &whole) {
    SplitByTrace(whole);
}

// Fill FDb.kpart with the parts of EXP, whose export request PB the signal of EXP
// names: the whole export, or one part per trace or resource as SETTING, the -partition
// row of the signal, says, or one per resource under -topic_from_attribute.  Set each
// part's topic and key.
static void BuildParts(otlptraf::FExport &exp, algo::memptr pb, otlptraf::FOtlpkafkapart &setting) {
    otlptraf::FDb &db = otlptraf::_db;
    command::otlptraf &cmd = db.cmdline;
    otlptraf::tracepart_RemoveAll();
    otlptraf::Kafkapart whole;
    whole.p_export = &exp;
    whole.pb = pb;
    whole.p_otlpkafkapart = &setting;
    otlptraf::FOtlpkafkaunit *unit = otlptraf::ind_otlpkafkaunit_Find(whole.p_otlpkafkapart->otlpkafkaunit);
    vrfy_(unit);
    otlptraf::split_Call(*unit, whole);
    tempstr meta_topic(cmd.topic_from_metadata_key != "" ? otlptraf::GetHeader(cmd.topic_from_metadata_key) : tempstr());
    tempstr meta_key(cmd.message_key_from_metadata_key != "" ? otlptraf::GetHeader(cmd.message_key_from_metadata_key) : tempstr());
    ind_beg(otlptraf::_db_kpart_curs, part, db) {
        tempstr attr_topic(cmd.topic_from_attribute != "" ? AttrTopic(part) : tempstr());
        part.topic = ch_N(meta_topic) ? strptr(meta_topic)
            : ch_N(attr_topic) ? strptr(attr_topic)
            : cmd.topic != "" ? strptr(cmd.topic)
            : strptr(exp.p_otlpsignal->kafkatopic);
        if (!part.haskey && ch_N(meta_key) > 0) {
            part.key = meta_key;
            part.haskey = true;
        }
    }ind_end;
}

// Add topic NAME to the run's topics, unless it is there or empty.
void otlptraf::AddTopic(strptr name) {
    if (elems_N(name) > 0 && !otlptraf::ind_topic_Find(name)) {
        otlptraf::FTopic &topic = otlptraf::topic_Alloc();
        topic.topic = name;
        vrfy_(otlptraf::topic_XrefMaybe(topic));
    }
}


// Return the partition PICK picks for its topic and key, through -partitioner and, for a
// keyed record under sticky_key, -hasher.
static otlptraf::FPartition &PickPartition(otlptraf::Partpick &pick) {
    otlptraf::FDb &db = otlptraf::_db;
    if (pick.key && db.p_partitioner->kafkapartitioner == "sticky_key") {
        otlptraf::hash_Call(*db.p_hasher, pick);
    } else {
        otlptraf::pick_Call(*db.p_partitioner, pick);
    }
    return *otlptraf::c_partition_Find(*pick.p_topic, pick.partition);
}

// Return a random number below N, from FDb.rng, which -seed fixes.
static u32 RandomBelow(u32 n) {
    otlptraf::_db.rng = otlptraf::Mix(otlptraf::_db.rng);
    return u32(otlptraf::_db.rng % n);
}

// Pick for an unkeyed record of sticky_key: the topic's sticky partition, picked at
// random for the first record of an export, avoiding the last export's when it can.
void otlptraf::kafkapartitioner_sticky_key_pick(otlptraf::Partpick &pick) {
    otlptraf::FTopic &topic = *pick.p_topic;
    u32 n = otlptraf::c_partition_N(topic);
    if (topic.sticky < 0) {
        topic.sticky = i32(RandomBelow(n));
        if (n > 1 && topic.sticky == topic.prev_sticky) {
            topic.sticky = i32((topic.sticky + 1 + RandomBelow(n - 1)) % n);
        }
    }
    pick.partition = topic.sticky;
}

// Pick the topic's partitions in turn.
void otlptraf::kafkapartitioner_round_robin_pick(otlptraf::Partpick &pick) {
    otlptraf::FTopic &topic = *pick.p_topic;
    pick.partition = i32(topic.next_rr++ % otlptraf::c_partition_N(topic));
}

// Pick the partition with the fewest records in flight; a tie goes to the lowest index.
// It scans the topic's partitions, the one pick whose cost grows with them.
void otlptraf::kafkapartitioner_least_backup_pick(otlptraf::Partpick &pick) {
    otlptraf::FTopic &topic = *pick.p_topic;
    pick.partition = 0;
    ind_beg(otlptraf::topic_c_partition_curs, part, topic) {
        if (part.n_inflight < otlptraf::c_partition_qFind(topic, pick.partition).n_inflight) {
            pick.partition = part.index;
        }
    }ind_end;
}

// Map the key to a partition as sarama's default hasher does: FNV-1a 32 as a signed int,
// mod the partitions, made positive.
void otlptraf::kafkahasher_sarama_compat_hash(otlptraf::Partpick &pick) {
    i32 h = i32(algo::Fnv1a32Step(2166136261U, (u8*)pick.key->ch_elems, ch_N(*pick.key)));
    i32 p = h % i32(otlptraf::c_partition_N(*pick.p_topic));
    pick.partition = p < 0 ? -p : p;
}

// Map the key to a partition as Kafka's default partitioner does: murmur2, top bit cleared.
void otlptraf::kafkahasher_murmur2_hash(otlptraf::Partpick &pick) {
    u32 h = algo::Murmur2(strptr_ToMemptr(*pick.key), 0x9747b28c);
    pick.partition = i32((h & 0x7fffffff) % otlptraf::c_partition_N(*pick.p_topic));
}

// Print the record PART holds as an otlptraf.record line: its topic, key, headers and
// value, a text value as it is and any other as hex.
static void PrintRecord(otlptraf::Kafkapart &part, kafka::Record &rec) {
    tempstr hdrs;
    ind_beg(kafka::Record_headers_curs, hdr, rec) {
        hdrs << (ch_N(hdrs) ? "," : "") << hdr.key << "=" << hdr.value;
    }ind_end;
    tempstr key;
    // a resource key is a hash of bytes; a trace id key prints as hex text already
    bool keytext = part.haskey && part.p_otlpkafkapart->otlpkafkaunit != "resource";
    if (part.haskey && !keytext) {
        algo::memptr_PrintHex(strptr_ToMemptr(part.key), key);
    }
    tempstr value;
    if (otlptraf::_db.p_encoding->text) {
        value = ch_Getary(rec.value);
    } else {
        algo::memptr_PrintHex(strptr_ToMemptr(rec.value), value);
    }
    prlog("otlptraf.record" << Keyval("topic", part.topic) << Keyval(keytext ? "key" : "keyhex", keytext ? strptr(part.key) : strptr(key))
          << Keyval("headers", hdrs) << Keyval("value", value));
}

// Add a record of PART, whose value PART.value holds and whose key PART.key holds when
// PART.haskey, with the run's headers.  Under -print, print it; else put it in its
// partition's batch.  A record past -max_message_bytes fails the export.
void otlptraf::AddRecord(otlptraf::Kafkapart &part) {
    otlptraf::FDb &db = otlptraf::_db;
    otlptraf::FExport &exp = *part.p_export;
    kafka::Record rec;
    if (part.haskey) {
        rec.key = part.key;
        kafka::key_SetPresent(rec);
    }
    rec.value = strptr((char*)part.value.ary_elems, part.value.ary_n);
    kafka::value_SetPresent(rec);
    ind_beg(otlptraf::_db_recheader_curs, hdr, db) {
        kafka::headers_Alloc(rec) = hdr;
    }ind_end;
    if (db.cmdline.signal_header) {
        kafka::Header &hdr = kafka::headers_Alloc(rec);
        hdr.key = "otelcol.signal";
        hdr.value = exp.p_otlpsignal->otlpsignal;
    }
    ind_beg(algo::Sep_curs, name, db.cmdline.include_metadata_keys, ',') {
        tempstr value(elems_N(name) ? otlptraf::GetHeader(name) : tempstr());
        if (ch_N(value) > 0) {
            kafka::Header &hdr = kafka::headers_Alloc(rec);
            hdr.key = name;
            hdr.value = value;
        }
    }ind_end;
    u64 size = ch_N(rec.key) + ch_N(rec.value);
    ind_beg(kafka::Record_headers_curs, hdr, rec) {
        size += ch_N(hdr.key) + ch_N(hdr.value);
    }ind_end;
    exp.n_record++;
    exp.n_byte += ch_N(rec.value);
    if (db.cmdline.print) {
        PrintRecord(part, rec);
    } else if (size > db.cmdline.max_message_bytes) {
        exp.err = tempstr() << "kafka record exceeds max message size" << Keyval("record_bytes", size)
                            << Keyval("max_message_bytes", db.cmdline.max_message_bytes);
    } else {
        otlptraf::Partpick pick;
        pick.p_topic = otlptraf::ind_topic_Find(part.topic);
        pick.key = part.haskey ? &part.key : NULL;
        vrfy(pick.p_topic && pick.p_topic->known, tempstr() << "otlptraf: a record names a topic the Metadata answer did not"
             << Keyval("topic", part.topic));
        otlptraf::FPartition &dest = PickPartition(pick);
        kafka::RecordBatch &batch = dest.batch;
        i64 now_ms = algo::CurrUnTime().value / 1000000;
        if (kafka::records_N(batch) == 0) {
            batch.base_timestamp = now_ms;
        }
        rec.offset_delta = i32(kafka::records_N(batch));
        rec.timestamp_delta = now_ms - batch.base_timestamp;
        batch.max_timestamp = now_ms;
        kafka::records_Alloc(batch) = rec;
        otlptraf::zd_partpend_Insert(*dest.p_conn, dest);
        otlptraf::zd_connpend_Insert(*dest.p_conn);
    }
}


// One record of the part's TracesData, LogsData or MetricsData protobuf: the same bytes
// as the Export*ServiceRequest, since both hold only field 1.
void otlptraf::otlpkafkaenc_otlp_proto_encode(otlptraf::Kafkapart &part) {
    otlptraf::AddRecord(part);
}

// One record of the part's OTLP JSON.
void otlptraf::otlpkafkaenc_otlp_json_encode(otlptraf::Kafkapart &part) {
    cstring json;
    vrfy(lib_otlp::PbufToJson(ary_Getary(part.value), *part.p_export->p_otlpsignal->p_lib, json),
         "otlptraf: lib_otlp does not print the part as OTLP JSON");
    ary_RemoveAll(part.value);
    ary_Addary(part.value, strptr_ToMemptr(json));
    otlptraf::AddRecord(part);
}

// Fill FDb.kpart with the parts of the export EXP: its next body as protobuf, split and
// keyed by BuildParts.  A -replay batch that does not convert, or whose signal has no
// -partition row, sets exp.err and fills no part, so it fails as one export.
static void ExportParts(otlptraf::FExport &exp) {
    otlptraf::kpart_RemoveAll();
    cstring body;
    bool json = false;
    otlptraf::NextBody(body, json, exp);
    algo::ByteAry pb;
    strptr signal = exp.p_otlpsignal->otlpsignal;
    otlptraf::FOtlpkafkapart *setting = otlptraf::ind_otlpkafkapart_Find(tempstr() << signal << "/" << otlptraf::_db.cmdline.partition);
    if (!json) {
        ary_Addary(pb, strptr_ToMemptr(body));
    } else if (!lib_otlp::JsonToPbuf(body, *exp.p_otlpsignal->p_lib, pb)) {
        exp.err = "a -replay batch does not convert to protobuf";
    }
    if (exp.err == "" && !setting) {
        exp.err = tempstr() << "-partition names no row of x2db.otlpkafkapart for the signal"
                            << Keyval("signal", signal) << Keyval("partition", otlptraf::_db.cmdline.partition);
    }
    if (exp.err == "") {
        BuildParts(exp, ary_Getary(pb), *setting);
    }
}

// Add the topic of each part of one pass over the exports: each -replay batch, or one
// synthetic export, built and then undone, so the ids of the run stay as they were.
static void AddAttrTopics() {
    otlptraf::FDb &db = otlptraf::_db;
    u64 next_id = db.next_id;
    u64 pass = db.pass;
    u32 i_replay = db.i_replay;
    frep_(i, otlptraf::replay_N() > 0 ? otlptraf::replay_N() : 1) {
        otlptraf::FExport &exp = otlptraf::fexport_Alloc();
        ExportParts(exp);
        ind_beg(otlptraf::_db_kpart_curs, part, db) {
            otlptraf::AddTopic(part.topic);
        }ind_end;
        otlptraf::fexport_Delete(exp);
    }
    db.next_id = next_id;
    db.pass = pass;
    db.i_replay = i_replay;
}

// Build the records of the export EXP: its parts, each through -encoding's hook.
static void BuildRecords(otlptraf::FExport &exp) {
    otlptraf::FDb &db = otlptraf::_db;
    ExportParts(exp);
    ind_beg(otlptraf::_db_kpart_curs, part, db) {
        otlptraf::encode_Call(*db.p_encoding, part);
    }ind_end;
}

// Print the records of the export EXP, one otlptraf.record line each, and send nothing.
// An export that builds no records (exp.err: a -replay batch that does not convert, or a
// signal with no -partition row) prints otlptraf.fail and raises the exit code.
void otlptraf::otlpframing_kafka_print(otlptraf::FExport &exp) {
    otlptraf::KafkaSetup();
    BuildRecords(exp);
    if (exp.err != "") {
        prerr("otlptraf.fail" << Keyval("err", exp.err) << Keyval("comment", "otlptraf writes no record of this export"));
        algo_lib::_db.exit_code++;
    }
}

// Write the export EXP as records: build them, then send one Produce request per leader.
// An export with no record, or one whose record failed, ends here.
void otlptraf::otlpframing_kafka_start(otlptraf::FExport &exp) {
    BuildRecords(exp);
    if (exp.err == "") {
        otlptraf::BeginSend(exp);
        otlptraf::ProduceExport(exp);
    } else {
        // the records built stay in their batches only until the next flush; drop them
        while (otlptraf::FConn *conn = otlptraf::zd_connpend_RemoveFirst()) {
            while (otlptraf::FPartition *part = otlptraf::zd_partpend_RemoveFirst(*conn)) {
                kafka::records_RemoveAll(part->batch);
            }
        }
    }
    if (exp.n_wait == 0) {
        tempstr fail;
        if (exp.err != "") {
            fail << Keyval("url", otlptraf::_db.cmdline.url) << Keyval("err", exp.err);
        }
        otlptraf::FinishExport(exp, exp.err == "", 0, fail);
    }
}


// Resolve the kafka flags once: the -encoding, -partition, -partitioner and -hasher rows,
// the codec, the -record_headers, and the topics of the run: -topic or each signal's
// kafkatopic, the -topic_from_metadata_key header, and the -topic_from_attribute string
// of each synthetic or -replay resource.
void otlptraf::KafkaSetup() {
    otlptraf::FDb &db = otlptraf::_db;
    command::otlptraf &cmd = db.cmdline;
    db.p_encoding = otlptraf::ind_otlpkafkaenc_Find(cmd.encoding);
    // each export takes the -partition row of its own signal (ExportParts): a synthetic
    // run needs the row of -signal, a -replay run a row of some signal
    bool part = false;
    ind_beg(otlptraf::_db_otlpkafkapart_curs, row, db) {
        bool signal = cmd.replay != "" || algo::Pathcomp(row.otlpkafkapart, "/LL") == cmd.signal;
        part = part || (signal && algo::Pathcomp(row.otlpkafkapart, "/LR") == cmd.partition);
    }ind_end;
    db.p_partitioner = otlptraf::ind_kafkapartitioner_Find(cmd.partitioner);
    db.p_hasher = otlptraf::ind_kafkahasher_Find(cmd.hasher);
    vrfy(db.p_encoding && part && db.p_partitioner && db.p_hasher, tempstr() << "otlptraf: a kafka flag names no row"
         << Keyval("encoding", cmd.encoding) << Keyval("partition", cmd.partition) << Keyval("partitioner", cmd.partitioner)
         << Keyval("hasher", cmd.hasher));
    vrfy(kafka::value_SetStrptrMaybe(db.compression, cmd.compression), tempstr() << "otlptraf: -compression names no codec"
         << Keyval("compression", cmd.compression));
    otlptraf::recheader_RemoveAll();
    ind_beg(algo::Sep_curs, pair, cmd.record_headers, ',') if (elems_N(algo::Trimmed(pair)) > 0) {
        vrfy(algo::FindChar(pair, '=') > 0, tempstr() << "otlptraf: -record_headers holds a pair that is no key=value" << Keyval("pair", pair));
        kafka::Header &hdr = otlptraf::recheader_Alloc();
        hdr.key = algo::Trimmed(algo::Pathcomp(pair, "=LL"));
        hdr.value = algo::Trimmed(algo::Pathcomp(pair, "=LR"));
    }ind_end;
}

// Open the kafka framing: resolve the flags and the topics, and connect to the broker of
// -url (OpenBootstrap).
void otlptraf::otlpframing_kafka_open(otlptraf::FDb &db) {
    command::otlptraf &cmd = db.cmdline;
    otlptraf::KafkaSetup();
    // the topics an export can name: each part's, as BuildParts picks it
    otlptraf::AddTopic(cmd.topic_from_metadata_key != "" ? strptr(otlptraf::GetHeader(cmd.topic_from_metadata_key)) : strptr());
    if (cmd.topic != "") {
        otlptraf::AddTopic(cmd.topic);
    } else {
        otlptraf::AddTopic(db.p_signal->kafkatopic);
        ind_beg(otlptraf::_db_replay_curs, replay, db) {
            otlptraf::AddTopic(replay.p_otlpsignal->kafkatopic);
        }ind_end;
    }
    if (cmd.topic_from_attribute != "") {
        AddAttrTopics();
    }
    otlptraf::OpenBootstrap();
}
