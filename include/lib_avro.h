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
// Header: include/lib_avro.h
//

#include "include/gen/lib_avro_gen.h"
#include "include/gen/lib_avro_gen.inl.h"

namespace lib_avro { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_avro/encode.cpp
    //

    // No JSON value has form none.
    //     (user-implemented function, prototype is in amc-generated header)
    // void avjson_none_fits(lib_avro::Fitctx &ctx); // serdedb.avjson:none

    // JSON null, or an omitted member.
    // void avjson_null_fits(lib_avro::Fitctx &ctx); // serdedb.avjson:null

    // JSON true or false.
    // void avjson_bool__fits(lib_avro::Fitctx &ctx); // serdedb.avjson:bool

    // A whole JSON number.
    // void avjson_whole_fits(lib_avro::Fitctx &ctx); // serdedb.avjson:whole

    // A JSON number.
    // void avjson_number_fits(lib_avro::Fitctx &ctx); // serdedb.avjson:number

    // A JSON string.
    // void avjson_string_fits(lib_avro::Fitctx &ctx); // serdedb.avjson:string

    // A JSON string; ReadBinary refuses a character above U+00FF.
    // void avjson_binary_fits(lib_avro::Fitctx &ctx); // serdedb.avjson:binary

    // A JSON object.
    // void avjson_object_fits(lib_avro::Fitctx &ctx); // serdedb.avjson:object

    // A JSON array.
    // void avjson_array_fits(lib_avro::Fitctx &ctx); // serdedb.avjson:array

    // Any JSON value; a union's encode picks the branch.
    // void avjson_any_fits(lib_avro::Fitctx &ctx); // serdedb.avjson:any

    // Refuse the JSON value of W: set the reason, which names the kind it does not encode as.
    void EncRefuse(lib_avro::Walk &w, algo::strptr reason);

    // No value has codec none.
    //     (user-implemented function, prototype is in amc-generated header)
    // void avscalar_none_encode(lib_avro::Walk &w); // serdedb.avscalar:none

    // A null writes nothing.
    // void avscalar_null_encode(lib_avro::Walk &w); // serdedb.avscalar:null

    // A boolean writes one byte.
    // void avscalar_boolean_encode(lib_avro::Walk &w); // serdedb.avscalar:boolean

    // A whole number writes a varint; one of 4 bytes (an int) refuses a value outside 32 bits.
    // void avscalar_whole_encode(lib_avro::Walk &w); // serdedb.avscalar:whole

    // A real writes IEEE 754 in its 4 or 8 bytes.
    // void avscalar_real_encode(lib_avro::Walk &w); // serdedb.avscalar:real

    // Bytes and a fixed write one byte per character of the string (ReadBinary): bytes after
    // their count, a fixed exactly its size.
    // void avscalar_binary_encode(lib_avro::Walk &w); // serdedb.avscalar:binary

    // A string writes its bytes after their length.
    // void avscalar_string_encode(lib_avro::Walk &w); // serdedb.avscalar:string

    // An enum writes the index of its symbol (ind_symbol).
    // void avscalar_enum__encode(lib_avro::Walk &w); // serdedb.avscalar:enum

    // A decimal writes the unscaled integer of its number (algo::ReadScaledMaybe) in big-endian
    // two's complement: a fixed in its size, a bytes in the fewest bytes after their count.
    // A number with more digits than the precision, or past the scale, refuses.
    // void avscalar_decimal_encode(lib_avro::Walk &w); // serdedb.avscalar:decimal

    // Encode W's JSON value as TYPE, one level deeper, by the hook of its shape
    // (avwire_<avwire>_encode), which calls EncodeValue again for each field or item.
    void EncodeValue(lib_avro::Walk &w, lib_avro::FType &type);

    // A kind with shape none (a field) has no value of its own.
    //     (user-implemented function, prototype is in amc-generated header)
    // void avwire_none_encode(lib_avro::Walk &w); // serdedb.avwire:none

    // A scalar of the JSON form of its type writes by its codec (avscalar_<avscalar>_encode).
    // void avwire_scalar_encode(lib_avro::Walk &w); // serdedb.avwire:scalar

    // A record writes each field's value from the member of its name, in declaration
    // order; an omitted member encodes as a null.
    // void avwire_fields_encode(lib_avro::Walk &w); // serdedb.avwire:fields

    // An array.
    // void avwire_blocks_encode(lib_avro::Walk &w); // serdedb.avwire:blocks

    // A map.
    // void avwire_keyblocks_encode(lib_avro::Walk &w); // serdedb.avwire:keyblocks

    // A union writes the index of the first branch whose JSON form the value has
    // (lib_avro.union), then the value as that branch, at the union's own depth.
    // void avwire_branch_encode(lib_avro::Walk &w); // serdedb.avwire:branch

    // -------------------------------------------------------------------
    // cpp/lib_avro/main.cpp
    //

    // Parse JSON, an Avro schema, into the schema named NAME and return it.  A schema
    // already loaded under NAME is returned as is, since a name identifies one text.  A
    // non-schema text returns NULL, loads nothing and leaves the reason in ERR.
    lib_avro::FSchema *SchemaLoad(algo::strptr name, algo::strptr json, algo::cstring &err);

    // Return whether TYPE is of kind KIND.
    bool KindQ(lib_avro::FType &type, lib_avro_KindEnum kind);

    // Return whether the decimal attributes of TYPE are valid, as the Avro specification
    // states them: a bytes or a fixed, a precision of 1 or more, a scale from 0 to the
    // precision, and a fixed size that holds the precision's digits.  A precision is at most
    // algo::MAX_SCALED_DIGIT (38), the widest decimal Parquet, Iceberg and Spark take, so the
    // scale bounds the text a value prints.
    bool DecimalValidQ(lib_avro::FType &type);

    // Return whether VALUE, a value of leaf TYPE, is one TYPE allows: an int (a date, a
    // time-millis) within 32 bits, a fixed of TYPE's size, an enum's symbol.  A walk of a body
    // reads only such values; a caller that sends its own events (SendEvent) checks with it.
    bool ValueFitsQ(lib_avro::FType &type, lib_avro::Value &value);

    // Walk BODY, a value of SCHEMA's root type, sending each event to W's consumer.  Return
    // whether the body held the value; W's buf is the body past it.
    bool WalkBody(lib_avro::Walk &w, lib_avro::FSchema &schema, algo::memptr body);

    // Look up PATH, field names and item keys joined by dots, in BODY, the Avro binary of
    // a value of SCHEMA's root type, and return what the walk found.  On found, VALUE holds
    // the value the path ends at: a null, a scalar, or only the kind of a compound.  A
    // union is read through to the branch the body took, so a path into another branch is
    // missing.  An empty PATH names the whole body.  The walk returns unparsed when the
    // body ends early or breaks the schema: a branch index out of range, an int outside
    // 32 bits, an enum index past the symbols.  It skips each value in front of the path
    // with a walk that has no consumer; its cost is linear in the body, whatever item count
    // a block claims.
    lib_avro::Find LookupField(lib_avro::FSchema &schema, algo::memptr body, algo::strptr path, lib_avro::Value &value);

    // Print BODY, an Avro binary value of SCHEMA's root type, as JSON onto the end of OUT,
    // and return whether the body holds exactly one such value and the printer kept its JSON
    // within MAX_BYTES; on failure ERR holds the reason and OUT is unchanged.  The printer
    // stops before a value whose most bytes would pass MAX_BYTES, so a JSON that fits can
    // fail.  The JSON is the form
    // EncodeJson reads: a record is an object of its fields, a union is its branch's value,
    // an enum its symbol, bytes and fixed strings of one character per byte, a decimal a
    // number with scale digits after the point, and another logical type its underlying
    // value (lib_avro.logical).  A block of items that take no bytes counts any number of
    // them, and each item prints at least one byte, so MAX_BYTES also bounds the time.
    bool PrintJson(lib_avro::FSchema &schema, algo::memptr body, i64 max_bytes, algo::cstring &out, algo::cstring &err);

    // Write to OUT the text a schema is stored and hashed as: JSON with no whitespace
    // between tokens, members in written order, so a pretty and a one-line schema share
    // one text and one id.  Return whether JSON parses.
    bool GetCanonText(algo::strptr json, algo::cstring &out);

    // Encode JSON NODE as a value of SCHEMA's root type, in Avro binary, onto the end of
    // OUT, and return whether it encodes; on failure ERR holds the reason and OUT is
    // unchanged.  The JSON is read as a person writes it: a record is an object of its
    // fields, a union takes the first branch the JSON type fits, an enum is its symbol,
    // bytes and fixed are strings, a decimal is a number, and an omitted record field is a
    // null.  JSON nested past kMaxWalkDepth values is refused.
    bool EncodeJson(lib_avro::FSchema &schema, lib_json::FNode *node, algo::ByteAry &out, algo::cstring &err);

    // -------------------------------------------------------------------
    // cpp/lib_avro/print.cpp
    //

    // No event prints nothing.
    //     (user-implemented function, prototype is in amc-generated header)
    // void walkevent_none_print(lib_avro::Walk &w); // serdedb.walkevent:none

    // A scalar prints in the JSON form its codec names, whose row the codec's table resolved as
    // it loaded (FAvscalar.p_jsonform): the walk's value fills each reading the form may print.
    // void walkevent_value_print(lib_avro::Walk &w); // serdedb.walkevent:value

    // A record opens an object, an array an array, a map an object.
    // void walkevent_begin_print(lib_avro::Walk &w); // serdedb.walkevent:begin

    // A field prints its name; its value is next.
    // void walkevent_field_print(lib_avro::Walk &w); // serdedb.walkevent:field

    // An item's key or value prints next, and places its own comma.
    // void walkevent_item_print(lib_avro::Walk &w); // serdedb.walkevent:item

    // A map key prints as a member name; the item's value is next.
    // void walkevent_key_print(lib_avro::Walk &w); // serdedb.walkevent:key

    // The record, array or map closes.
    // void walkevent_end_print(lib_avro::Walk &w); // serdedb.walkevent:end

    // Make PrintEvent the consumer of W, printing each event as JSON onto the end of OUT,
    // up to MAX_BYTES past its present end; an event that may pass them stops the walk.
    void PrintStart(lib_avro::Walk &w, algo::cstring &out, i64 max_bytes);

    // -------------------------------------------------------------------
    // cpp/lib_avro/schema.cpp
    //

    // Read JSON NODE as a type of SCHEMA under namespace NS, DEPTH levels deep, and return
    // it, or NULL with the reason in ERR.  A string is a bare kind (serdedb.avkind bare) or
    // an earlier type's name, an array is a union, an object declares a type.
    lib_avro::FType *ParseType(lib_avro::FSchema &schema, lib_json::FNode *node, algo::strptr ns, int depth, algo::cstring &err);

    // A declaration of kind none: no keyword makes one.
    //     (user-implemented function, prototype is in amc-generated header)
    // void avkind_none_parse(lib_avro::Parsectx &ctx); // serdedb.avkind:none

    // {"type":"null"}.
    // void avkind_null_parse(lib_avro::Parsectx &ctx); // serdedb.avkind:null

    // {"type":"boolean"}.
    // void avkind_boolean_parse(lib_avro::Parsectx &ctx); // serdedb.avkind:boolean

    // {"type":"int"}, which may carry a logicalType (date, time-millis).
    // void avkind_int__parse(lib_avro::Parsectx &ctx); // serdedb.avkind:int

    // {"type":"long"}, which may carry a logicalType (a time or a timestamp).
    // void avkind_long__parse(lib_avro::Parsectx &ctx); // serdedb.avkind:long

    // {"type":"float"}.
    // void avkind_float__parse(lib_avro::Parsectx &ctx); // serdedb.avkind:float

    // {"type":"double"}.
    // void avkind_double__parse(lib_avro::Parsectx &ctx); // serdedb.avkind:double

    // {"type":"bytes"}, which may carry a decimal.
    // void avkind_bytes_parse(lib_avro::Parsectx &ctx); // serdedb.avkind:bytes

    // {"type":"string"}, which may carry a uuid.
    // void avkind_string_parse(lib_avro::Parsectx &ctx); // serdedb.avkind:string

    // A record (keyword record or error): its fields, read after the record is registered,
    // so a field may name the record.
    // void avkind_record_parse(lib_avro::Parsectx &ctx); // serdedb.avkind:record

    // An enum: its symbols, in index order (c_symbol) and by name (ind_symbol).  Avro
    // requires each symbol once, so a second symbol of a name is refused.
    // void avkind_enum__parse(lib_avro::Parsectx &ctx); // serdedb.avkind:enum

    // An array: its item type.
    // void avkind_array_parse(lib_avro::Parsectx &ctx); // serdedb.avkind:array

    // A map: its value type.
    // void avkind_map_parse(lib_avro::Parsectx &ctx); // serdedb.avkind:map

    // A union is a JSON array, never a declaration (lib_avro::ParseType).
    // void avkind_union__parse(lib_avro::Parsectx &ctx); // serdedb.avkind:union

    // A fixed: its size, and a logicalType it may carry (decimal, duration).
    // void avkind_fixed_parse(lib_avro::Parsectx &ctx); // serdedb.avkind:fixed

    // A field is an element of a record's fields array, never a declaration (ParseFields).
    // void avkind_field_parse(lib_avro::Parsectx &ctx); // serdedb.avkind:field

    // Mark every type of SCHEMA that encodes in zero bytes.  A record names its fields'
    // types, which may be declared later or be the record itself, so passes run until one
    // marks nothing.  A record reaching itself through no union stays unmarked: it holds
    // no finite value, and a walk refuses each body of it at kMaxWalkDepth.
    void SetZerosize(lib_avro::FSchema &schema);

    // -------------------------------------------------------------------
    // cpp/lib_avro/walk.cpp
    //

    // Read a length-prefixed byte string off BUF into OUT; return whether BUF held one.
    bool TakeString(algo::memptr &buf, algo::memptr &out);

    // Read the head of a block of CONTAINER off BUF into COUNT and return whether BUF held
    // one the body can hold.  A negative count is followed by the block's byte size, which
    // is read and skipped, and COUNT is then the item count.  An item of at least one byte
    // bounds the count by the bytes left.
    bool TakeBlockCount(algo::memptr &buf, lib_avro::FType &container, i64 &count);

    // No value has codec none.
    //     (user-implemented function, prototype is in amc-generated header)
    // void avscalar_none_read(lib_avro::Walk &w); // serdedb.avscalar:none

    // A null holds nothing to read.
    // void avscalar_null_read(lib_avro::Walk &w); // serdedb.avscalar:null

    // A boolean is one byte, nonzero for true.
    // void avscalar_boolean_read(lib_avro::Walk &w); // serdedb.avscalar:boolean

    // A whole number is a zigzag varint; one of 4 bytes (an int) outside 32 bits refuses.
    // void avscalar_whole_read(lib_avro::Walk &w); // serdedb.avscalar:whole

    // A real is IEEE 754 in 4 (a float) or 8 (a double) little-endian bytes.
    // void avscalar_real_read(lib_avro::Walk &w); // serdedb.avscalar:real

    // Bytes are a length-prefixed string, and a fixed is its size in bytes (ReadBytes).
    // void avscalar_binary_read(lib_avro::Walk &w); // serdedb.avscalar:binary

    // A string is a length-prefixed string.
    // void avscalar_string_read(lib_avro::Walk &w); // serdedb.avscalar:string

    // An enum is an index into the symbols; the value holds the index and the symbol.
    // void avscalar_enum__read(lib_avro::Walk &w); // serdedb.avscalar:enum

    // A decimal is the bytes of its bytes or fixed: a two's complement integer of 1 byte or
    // more that fits 128 bits (algo::DecodeBEIntN).  Each walk reads a value here, so a
    // writer takes only a value its reader prints.
    // void avscalar_decimal_read(lib_avro::Walk &w); // serdedb.avscalar:decimal

    // Send the event EVENT about TYPE to W's consumer, unless the walk has stopped or
    // failed.  A walk sends each event here, and so does lib_parquet::Assemble, which
    // reads a Parquet row back as the events of its Avro body.
    void SendEvent(lib_avro::Walk &w, lib_avro::FType &type, u8 event);

    // Walk the value of TYPE at the front of W's body in the hook of its shape
    // (avwire_<avwire>_walk).  A union walks its branch here too, at its own depth.
    void WalkShape(lib_avro::Walk &w, lib_avro::FType &type);

    // Go one value deeper into W, and return whether the walk goes on: a value nested past
    // kMaxWalkDepth is refused.  The caller leaves the level with w.depth--.
    bool EnterMaybe(lib_avro::Walk &w);

    // Walk the value of TYPE at the front of W's body, one level deeper; a body nested
    // past kMaxWalkDepth values is refused.  The recursion runs through the shape's hook:
    // WalkValue, lib_avro::WalkShape, avwire_fields_walk or WalkBlocks, then WalkValue for each part.
    // A walk with no consumer passes over a zero-size value in one step, since a tree of
    // zero-size records (L1 {a:L0, b:L0}, ...) has 2^depth leaves and no byte to read.
    void WalkValue(lib_avro::Walk &w, lib_avro::FType &type);

    // A kind with shape none (a field) has no value of its own.
    //     (user-implemented function, prototype is in amc-generated header)
    // void avwire_none_walk(lib_avro::Walk &w); // serdedb.avwire:none

    // A scalar: the type's codec reads it (avscalar_<avscalar>_read), and the consumer gets it.
    // void avwire_scalar_walk(lib_avro::Walk &w); // serdedb.avwire:scalar

    // A record: begin, each field's name and value in declaration order, end.
    // void avwire_fields_walk(lib_avro::Walk &w); // serdedb.avwire:fields

    // An array.
    // void avwire_blocks_walk(lib_avro::Walk &w); // serdedb.avwire:blocks

    // A map.
    // void avwire_keyblocks_walk(lib_avro::Walk &w); // serdedb.avwire:keyblocks

    // Read a union's branch index off W's body and return the branch it names; NULL, and
    // the walk refused, when there is none.
    lib_avro::FType *TakeBranch(lib_avro::Walk &w, lib_avro::FType &union_);

    // A union: the branch the body names, walked as the union's value; no event of its own.
    // Avro has no union directly in a union, so the branch is never one.
    //     (user-implemented function, prototype is in amc-generated header)
    // void avwire_branch_walk(lib_avro::Walk &w); // serdedb.avwire:branch

    // Walk W past the items of CONTAINER, an array or map at its first block, up to the child
    // COMP names: a map key, or a decimal array index.  Return whether the child is there;
    // its value is next in the body.  Items that take no bytes are counted past, a block at
    // a time, so the seek costs no time per item.
    bool SeekItem(lib_avro::Walk &w, lib_avro::FType &container, algo::strptr comp);

    // Walk W past the fields of RECORD in front of its field COMP, found by name first
    // (ind_child), so a name the record lacks reads no byte.  Return the field, or NULL.
    lib_avro::FType *SeekField(lib_avro::Walk &w, lib_avro::FType &record, algo::strptr comp);
}
