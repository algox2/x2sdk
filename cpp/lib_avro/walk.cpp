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
// Source: cpp/lib_avro/walk.cpp
//
// The walk of an Avro body.
// - WalkValue calls the hook of the form of the type (avwire_<avwire>_walk).
// - That hook reads a scalar through the codec of the type (avscalar_<avscalar>_read),
//   or it walks the parts of a record, array, map or union.
// - The walk sends each event (serdedb.walkevent) to its consumer, h_event.
// - A walk refuses a body deeper than kMaxWalkDepth values.
// - SeekField steps over the values before a field.  LookupField (main.cpp) uses it.

#include "include/algo.h"
#include "include/lib_avro.h"
#include "include/lib_json.h"

#include <charconv>
#include <cmath>

// Deepest nesting of values a walk enters.  A schema nests at most kMaxSchemaDepth types,
// but a recursive one nests a body to any depth (a linked list is one level per node),
// and each level costs C++ stack: a walk of 9000 levels runs in 2 MB and fails in 1 MB,
// so this bound takes at most about 2.3 MB of the 8 MB default stack.
static const int kMaxWalkDepth = 10000;

// Read a length-prefixed byte string off BUF into OUT; return whether BUF held one.
bool lib_avro::TakeString(algo::memptr &buf, algo::memptr &out) {
    i64 n = 0;
    bool ret = algo::DecodeVLCLEI64Z(buf, n);
    ret = ret && algo::DecodeNBytes(buf, n, out);
    return ret;
}

// Return whether the items of CONTAINER, an array or map, take zero bytes, so a block
// is passed over without a step per item.  A map item holds a key, which takes bytes.
static bool ZeroItemQ(lib_avro::FType &container) {
    return KindQ(container, lib_avro_Kind_array) && container.p_items && container.p_items->zerosize;
}

// Read the head of a block of CONTAINER off BUF into COUNT and return whether BUF held
// one the body can hold.  A negative count is followed by the block's byte size, which
// is read and skipped, and COUNT is then the item count.  An item of at least one byte
// bounds the count by the bytes left.
bool lib_avro::TakeBlockCount(algo::memptr &buf, lib_avro::FType &container, i64 &count) {
    bool ret = algo::DecodeVLCLEI64Z(buf, count);
    if (ret && count < 0) {
        i64 size = 0;
        // INT64_MIN has no positive value, so the block fails before the negation
        ret = algo::DecodeVLCLEI64Z(buf, size) && count != INT64_MIN;
        count = ret ? -count : count;
    }
    ret = ret && (ZeroItemQ(container) || count <= i64(buf.n_elems));
    return ret;
}

// Read the bytes of a bytes or a fixed as the value's text: a fixed holds its size, a
// bytes a length and then that many.
static void ReadBytes(lib_avro::Walk &w) {
    algo::memptr bytes;
    lib_avro::FType &type = *w.p_type;
    w.ok = KindQ(type, lib_avro_Kind_fixed) ? algo::DecodeNBytes(w.buf, type.size, bytes) : lib_avro::TakeString(w.buf, bytes);
    w.value.str = algo::memptr_ToStrptr(bytes);
}

// No value has codec none.
void lib_avro::avscalar_none_read(lib_avro::Walk &w) {
    w.ok = false;
}

// A null holds nothing to read.
void lib_avro::avscalar_null_read(lib_avro::Walk &w) {
    (void)w;
}

// A boolean is one byte, nonzero for true.
void lib_avro::avscalar_boolean_read(lib_avro::Walk &w) {
    bool b = false;
    w.ok = algo::DecodeBoolean(w.buf, b);
    w.value.i = b;
}

// A whole number is a zigzag varint; one of 4 bytes (an int) outside 32 bits refuses.
void lib_avro::avscalar_whole_read(lib_avro::Walk &w) {
    w.ok = algo::DecodeVLCLEI64Z(w.buf, w.value.i);
    w.ok = w.ok && (w.p_type->size == 8 || (w.value.i >= INT32_MIN && w.value.i <= INT32_MAX));
}

// A real is IEEE 754 in 4 (a float) or 8 (a double) little-endian bytes.
void lib_avro::avscalar_real_read(lib_avro::Walk &w) {
    float f = 0;
    if (w.p_type->size == 4) {
        w.ok = algo::DecodeLEF32(w.buf, f);
        w.value.d = f;
    } else {
        w.ok = algo::DecodeLEF64(w.buf, w.value.d);
    }
}

// Bytes are a length-prefixed string, and a fixed is its size in bytes (ReadBytes).
void lib_avro::avscalar_binary_read(lib_avro::Walk &w) {
    ReadBytes(w);
}

// A string is a length-prefixed string.
void lib_avro::avscalar_string_read(lib_avro::Walk &w) {
    ReadBytes(w);
}

// An enum is an index into the symbols; the value holds the index and the symbol.
void lib_avro::avscalar_enum__read(lib_avro::Walk &w) {
    lib_avro::FType &type = *w.p_type;
    w.ok = algo::DecodeVLCLEI64Z(w.buf, w.value.i);
    w.ok = w.ok && w.value.i >= 0 && w.value.i < c_symbol_N(type);
    w.value.str = w.ok ? algo::strptr(c_symbol_Find(type, u32(w.value.i))->name) : algo::strptr();
}

// A decimal is the bytes of its bytes or fixed: a two's complement integer of 1 byte or
// more that fits 128 bits (algo::DecodeBEIntN).  Each walk reads a value here, so a
// writer takes only a value its reader prints.
void lib_avro::avscalar_decimal_read(lib_avro::Walk &w) {
    ReadBytes(w);
    algo::memptr bytes = algo::strptr_ToMemptr(w.value.str);
    i128 unscaled = 0;
    w.ok = w.ok && algo::DecodeBEIntN(bytes, elems_N(bytes), unscaled);
    w.value.dec = u128(unscaled);
}

// Send the event EVENT about TYPE to W's consumer, unless the walk has stopped or
// failed.  A walk sends each event here, and so does lib_parquet::Assemble, which
// reads a Parquet row back as the events of its Avro body.
void lib_avro::SendEvent(lib_avro::Walk &w, lib_avro::FType &type, u8 event) {
    w.p_type = &type;
    w.event = event;
    if (w.ok && !w.stop) {
        lib_avro::h_event_Call(w, w);
    }
}

// Walk the value of TYPE at the front of W's body in the hook of its shape
// (avwire_<avwire>_walk).  A union walks its branch here too, at its own depth.
void lib_avro::WalkShape(lib_avro::Walk &w, lib_avro::FType &type) {
    w.p_type = &type;
    lib_avro::walk_Call(*type.p_kind->p_wire, w);
}

// Go one value deeper into W, and return whether the walk goes on: a value nested past
// kMaxWalkDepth is refused.  The caller leaves the level with w.depth--.
bool lib_avro::EnterMaybe(lib_avro::Walk &w) {
    w.depth++;
    if (w.depth > kMaxWalkDepth && w.ok && w.err) {
        *w.err << "the value nests deeper than " << kMaxWalkDepth << " levels";
    }
    w.ok = w.ok && w.depth <= kMaxWalkDepth;
    return w.ok;
}

// Walk the value of TYPE at the front of W's body, one level deeper; a body nested
// past kMaxWalkDepth values is refused.  The recursion runs through the shape's hook:
// WalkValue, lib_avro::WalkShape, avwire_fields_walk or WalkBlocks, then WalkValue for each part.
// A walk with no consumer passes over a zero-size value in one step, since a tree of
// zero-size records (L1 {a:L0, b:L0}, ...) has 2^depth leaves and no byte to read.
void lib_avro::WalkValue(lib_avro::Walk &w, lib_avro::FType &type) {
    bool pass = !w.h_event && type.zerosize;
    if (lib_avro::EnterMaybe(w) && !w.stop && !pass) {
        lib_avro::WalkShape(w, type);
    }
    w.depth--;
}

// A kind with shape none (a field) has no value of its own.
void lib_avro::avwire_none_walk(lib_avro::Walk &w) {
    w.ok = false;
}

// A scalar: the type's codec reads it (avscalar_<avscalar>_read), and the consumer gets it.
void lib_avro::avwire_scalar_walk(lib_avro::Walk &w) {
    lib_avro::FType &type = *w.p_type;
    w.value = lib_avro::Value();
    w.value.kind.value = type.p_kind->id;
    lib_avro::read_Call(*type.p_scalar, w);
    lib_avro::SendEvent(w, type, lib_avro_Walk_event_value);
}

// A record: begin, each field's name and value in declaration order, end.
void lib_avro::avwire_fields_walk(lib_avro::Walk &w) {
    lib_avro::FType &record = *w.p_type;
    lib_avro::SendEvent(w, record, lib_avro_Walk_event_begin);
    ind_beg(lib_avro::type_zd_child_curs, field, record) if (w.ok && !w.stop) {
        lib_avro::SendEvent(w, field, lib_avro_Walk_event_field);
        lib_avro::WalkValue(w, *field.p_items);
    }ind_end;
    lib_avro::SendEvent(w, record, lib_avro_Walk_event_end);
}

// Read a map key into W's value and send it.
static void WalkKey(lib_avro::Walk &w, lib_avro::FType &map) {
    algo::memptr key;
    w.ok = lib_avro::TakeString(w.buf, key);
    w.value = lib_avro::Value();
    w.value.str = algo::memptr_ToStrptr(key);
    lib_avro::SendEvent(w, map, lib_avro_Walk_event_key);
}

// The items of an array, or with KEY set a map, block by block up to the zero count:
// begin, each item (its key, then its value), end.  A walk with no consumer passes a
// block of items that take no bytes in one step, so a count the body claims costs no time.
static void WalkBlocks(lib_avro::Walk &w, bool key) {
    lib_avro::FType &container = *w.p_type;
    i64 count = 1;
    lib_avro::SendEvent(w, container, lib_avro_Walk_event_begin);
    while (w.ok && !w.stop && count != 0) {
        w.ok = lib_avro::TakeBlockCount(w.buf, container, count);
        bool pass = !w.h_event && ZeroItemQ(container);
        for (i64 i = 0; w.ok && !w.stop && !pass && i < count; i++) {
            lib_avro::SendEvent(w, container, lib_avro_Walk_event_item);
            if (key) {
                WalkKey(w, container);
            }
            lib_avro::WalkValue(w, *container.p_items);
        }
    }
    lib_avro::SendEvent(w, container, lib_avro_Walk_event_end);
}

// An array.
void lib_avro::avwire_blocks_walk(lib_avro::Walk &w) {
    WalkBlocks(w, false);
}

// A map.
void lib_avro::avwire_keyblocks_walk(lib_avro::Walk &w) {
    WalkBlocks(w, true);
}

// Read a union's branch index off W's body and return the branch it names; NULL, and
// the walk refused, when there is none.
lib_avro::FType *lib_avro::TakeBranch(lib_avro::Walk &w, lib_avro::FType &union_) {
    i64 idx = -1;
    w.ok = w.ok && algo::DecodeVLCLEI64Z(w.buf, idx) && idx >= 0 && idx < c_branch_N(union_);
    return w.ok ? c_branch_Find(union_, u64(idx)) : NULL;
}

// A union: the branch the body names, walked as the union's value; no event of its own.
// Avro has no union directly in a union, so the branch is never one.
void lib_avro::avwire_branch_walk(lib_avro::Walk &w) {
    lib_avro::FType *branch = lib_avro::TakeBranch(w, *w.p_type);
    if (branch) {
        lib_avro::WalkShape(w, *branch);
    }
}

// Walk W past the items of CONTAINER, an array or map at its first block, up to the child
// COMP names: a map key, or a decimal array index.  Return whether the child is there;
// its value is next in the body.  Items that take no bytes are counted past, a block at
// a time, so the seek costs no time per item.
bool lib_avro::SeekItem(lib_avro::Walk &w, lib_avro::FType &container, algo::strptr comp) {
    bool map = KindQ(container, lib_avro_Kind_map);
    bool zero = ZeroItemQ(container);
    i64 want = -1;
    bool found = false;
    i64 count = 1;
    bool done = !map && !(i64_ReadStrptrMaybe(want, comp) && want >= 0);
    while (w.ok && !found && !done) {
        w.ok = lib_avro::TakeBlockCount(w.buf, container, count);
        done = count == 0;
        bool pass = zero && want >= count;
        found = w.ok && zero && !done && !pass;
        want -= pass ? count : 0;
        for (i64 i = 0; w.ok && !found && !done && !pass && i < count; i++) {
            if (map) {
                WalkKey(w, container);
            }
            found = map ? w.value.str == comp : want == 0;
            want--;
            if (!found) {
                lib_avro::WalkValue(w, *container.p_items);
            }
        }
    }
    return w.ok && found;
}

// Walk W past the fields of RECORD in front of its field COMP, found by name first
// (ind_child), so a name the record lacks reads no byte.  Return the field, or NULL.
lib_avro::FType *lib_avro::SeekField(lib_avro::Walk &w, lib_avro::FType &record, algo::strptr comp) {
    lib_avro::FType *target = lib_avro::ind_child_Find(record, comp);
    bool before = target != NULL;
    ind_beg(lib_avro::type_zd_child_curs, field, record) if (w.ok && before) {
        before = &field != target;
        if (before) {
            lib_avro::WalkValue(w, *field.p_items);
        }
    }ind_end;
    return w.ok ? target : NULL;
}
