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
// Target: lib_avro (lib) -- Reads an Avro schema. Reads, writes and prints the binary body of a record
// Exceptions: yes
// Source: cpp/lib_avro/print.cpp
//
// The JSON printer of an Avro body.  It is a consumer of the walk
// (walkevent_<walkevent>_print).  Each scalar prints in the JSON form its codec names
// (serdedb.avscalar.jsonform, dmmeta.jsonform, FAvscalar.p_jsonform), through the JSON writer of
// lib_json.

#include "include/algo.h"
#include "include/lib_avro.h"
#include "include/lib_json.h"

// No event prints nothing.
void lib_avro::walkevent_none_print(lib_avro::Walk &w) {
    (void)w;
}

// A scalar prints in the JSON form its codec names, whose row the codec's table resolved as
// it loaded (FAvscalar.p_jsonform): the walk's value fills each reading the form may print.
void lib_avro::walkevent_value_print(lib_avro::Walk &w) {
    lib_json::Jsonval val;
    val.text = &lib_json::JsonValue(w.json);
    val.i = w.value.i;
    val.d = w.value.d;
    val.f32 = w.p_type->size == 4;
    val.dec = w.value.dec;
    val.scale = w.p_type->scale;
    val.bytes = w.value.str;
    lib_json::print_Call(*w.p_type->p_scalar->p_jsonform, val);
}

// A record opens an object, an array an array, a map an object.
void lib_avro::walkevent_begin_print(lib_avro::Walk &w) {
    lib_json::JsonBegin(w.json, !KindQ(*w.p_type, lib_avro_Kind_array));
}

// A field prints its name; its value is next.
void lib_avro::walkevent_field_print(lib_avro::Walk &w) {
    lib_json::JsonKey(w.json, w.p_type->fullname);
}

// An item's key or value prints next, and places its own comma.
void lib_avro::walkevent_item_print(lib_avro::Walk &w) {
    (void)w;
}

// A map key prints as a member name; the item's value is next.
void lib_avro::walkevent_key_print(lib_avro::Walk &w) {
    lib_json::JsonKey(w.json, w.value.str);
}

// The record, array or map closes.
void lib_avro::walkevent_end_print(lib_avro::Walk &w) {
    lib_json::JsonEnd(w.json, !KindQ(*w.p_type, lib_avro_Kind_array));
}

// Return the most bytes the event of W prints: each byte of a field name, a map key or a
// string, bytes, fixed or enum value can print as 6 (an escape, \u00XX), and the rest of
// any event (a number, the punctuation, a comma) takes at most kMaxEventText.
static i64 EventTextMax(lib_avro::Walk &w) {
    static const i64 kMaxEventText = 64;
    bool text = w.event == lib_avro_Walk_event_key
        || (w.event == lib_avro_Walk_event_value
            && (lib_avro::KindQ(*w.p_type, lib_avro_Kind_string) || lib_avro::KindQ(*w.p_type, lib_avro_Kind_bytes)
                || lib_avro::KindQ(*w.p_type, lib_avro_Kind_fixed) || lib_avro::KindQ(*w.p_type, lib_avro_Kind_enum)));
    i64 n = w.event == lib_avro_Walk_event_field ? ch_N(w.p_type->fullname) : text ? elems_N(w.value.str) : 0;
    return n * 6 + kMaxEventText;
}

// The consumer of PrintJson: print the event (walkevent_<walkevent>_print), unless the most
// it may print takes the text past its limit; then the walk stops, and the text stays
// within the limit.
static void PrintEvent(lib_avro::Walk &w) {
    w.stop = i64(ch_N(*w.text)) + EventTextMax(w) > w.textmax;
    if (!w.stop) {
        lib_avro::print_Call(lib_avro::ind_walkevent_id_FindX(w.event), w);
    }
}

// Make PrintEvent the consumer of W, printing each event as JSON onto the end of OUT,
// up to MAX_BYTES past its present end; an event that may pass them stops the walk.
void lib_avro::PrintStart(lib_avro::Walk &w, algo::cstring &out, i64 max_bytes) {
    w.text = &out;
    lib_json::JsonStart(w.json, out);
    w.textmax = ch_N(out) + max_bytes;
    lib_avro::h_event_Set1(w, w, PrintEvent);
}
