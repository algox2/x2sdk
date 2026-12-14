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
// Target: lib_x2cli (lib) -- Client library for connecting to X2
// Exceptions: yes
// Source: cpp/lib_x2cli/schema.cpp
//
// The schema loader.  An x2.AvroMsg names its schema by an x2.SchemaId on /sys/schema, and an
// app's openacr message names its layout by type number, whose x2db.appmsg row /sys/schema
// keeps under appmsg/<type>.  A client that loads schemas opens /sys/schema under a request id
// of the library's own; the loader takes every record of that stream, so the app sees none of
// its answers and a client that loads schemas reads no /sys/schema itself.
// A record that names a missing schema goes on its stream's park, with every later message of
// that stream behind it, and the connection keeps reading, because the key query's answer
// arrives on the same connection.  An in-order client parks its whole merge in one park.  A
// parked message asks for every schema it names, and a protobuf body never parks.  While
// max_schema_miss key queries are out, a schema to ask for gets no row: the park waits for
// room (FDb.zd_park_room), whatever stream holds the queries out, and the settle of any query
// delivers it again (SchemaRoomDrain).
// A payload schema's key is the hash of its text, which every reader checks, and a producer
// waits for the commit before publishing a record that names it, so an answer settles its id
// for the life of the process.  An id /sys/schema does not hold is unknown, and its records are
// delivered with every field absent.  An unknown that a gateway's answer settled sets
// FSchema.answered; a refused /sys/schema or a failed, unsent or expired query leaves it
// clear.  An unknown that no answer settled is asked again when a record that arrived after
// it settled names it a second or more after (StaleQ), unless /sys/schema was refused.  Past
// max_schema_miss unknown rows that no parked message pins (FPin), the oldest is deleted
// (SchemaUnknownList) and asked for again when met again; the head message of each park
// pins a row for each schema it names.  A type number that settled unknown is asked again
// the same way, because a reader's key query can reach a committer before the number's
// record does.
// A checkpointing client loads no schemas, since its input reaches the checkpoint layer as it
// arrives (CkptRecord) and cannot wait on a park.
// A key query carries a deadline only when the client sets schema_wait_sec (x2s3 does; 0, the
// default, means none).  A query out past it expires (SchemaExpire): its schema settles
// unknown with no answer, so the parks that wait for it, or for its room, go on, and a
// record that arrives later asks again (StaleQ).  A key query's request id lies in
// [KEY_QUERY_BASE, KEY_QUERY_END), so its answer, end or error is the loader's by the id
// alone, also after it expired (SchemaReqQ), and a late SchemaMsg still settles the schema
// known (SchemaLearn).
//

#include "include/algo.h"
#include "include/lib_x2cli.h"
#include "include/lib_avro.h"

// -----------------------------------------------------------------------------

// Return the request id of a new key query of the loader's: a library id (from 2^40)
// moved into [KEY_QUERY_BASE, KEY_QUERY_END).
static x2::RequestId KeyQueryId() {
    x2::RequestId ret = lib_x2cli::NextLibRequestId();
    ret.value = ret.value - (u64(1) << 40) + lib_x2cli::KEY_QUERY_BASE;
    return ret;
}

// Make REQUEST_ID the id of the key query out for SCHEMA, the null id when none is out.
// This is the one place the id changes, so FDb.ind_schema_req finds each query out.
void lib_x2cli::SchemaReqSet(lib_x2cli::FSchema &schema, x2::RequestId request_id) {
    lib_x2cli::ind_schema_req_Remove(schema);
    schema.request_id = request_id;
    if (request_id != x2::RequestId()) {
        vrfy_(lib_x2cli::ind_schema_req_InsertMaybe(schema));
    }
}

// Send the key query of every schema on zd_schema_ask, once /sys/schema is open on a
// connection, and move each to zd_schema_asked.  One query per id, under a request id of its
// own, so an error names the schema it is about.  Without an open schema stream the queries
// wait, and the open's answer sends them.
static void SchemaAskDrain() {
    lib_x2cli::FConn *conn = lib_x2cli::_db.schema_stream_id.value ? lib_x2cli::StreamConn(lib_x2cli::_db.schema_stream_id) : NULL;
    while (conn && !lib_x2cli::zd_schema_ask_EmptyQ()) {
        lib_x2cli::FSchema &schema = *lib_x2cli::zd_schema_ask_RemoveFirst();
        SchemaReqSet(schema, KeyQueryId());
        schema.conn = conn->conn;
        schema.state = lib_x2cli_Schemastate_asked;
        schema.asked_at = algo::CurrUnTime();
        lib_x2cli::zd_schema_asked_Insert(schema);
        algo::ByteAry key;
        tempstr keytext(schema.apptype != 0 ? lib_x2prot::GetAppmsgKey(schema.apptype) : tempstr() << schema.schema_id);
        lib_x2cli::Key_FmtAppend(key, keytext);
        algo::ByteAry buf;
        lib_x2cli::UGQueryKeyMsg_FmtByteAry(buf, schema.request_id, lib_x2cli::_db.schema_stream_id, ary_Getary(key));
        lib_x2cli::SendMsg(*conn, ary_Getary(buf));
        lib_x2cli::_db.trace.n_schema_query++;
    }
}

// Return whether max_schema_miss key queries are out or queued, so that a schema to ask for
// waits for room (FDb.zd_park_room): a record that names it parks until a query settles, and
// the ids a writer picks add no row past the cap.  A refused /sys/schema asks nothing, and a
// max_schema_miss of 0 frees no room, so neither waits.
static bool SchemaFullQ() {
    i32 n = lib_x2cli::zd_schema_ask_N() + lib_x2cli::zd_schema_asked_N();
    return !lib_x2cli::_db.schema_refused && n > 0 && n >= i32(lib_x2cli::_db.max_schema_miss);
}

// Return the schema with id ID, creating it unasked when no record named it before.
// APPTYPE, when not 0, makes it the record of that type number, which /sys/schema keeps
// under appmsg/<type> (lib_x2prot::GetAppmsgSchemaId).
static lib_x2cli::FSchema &SchemaFind(x2::SchemaId id, u32 apptype) {
    lib_x2cli::FSchema *schema = lib_x2cli::ind_schema_Find(id);
    if (!schema) {
        schema = &lib_x2cli::schema_Alloc();
        schema->schema_id = id;
        schema->apptype = apptype;
        vrfy_(lib_x2cli::schema_XrefMaybe(*schema));
    }
    return *schema;
}

// Put SCHEMA, unknown, on the list of unknown schemas unless a parked message pins it, and
// forget the oldest unknown schemas past max_schema_miss.  A writer picks the ids its records
// name, so the unknown ones are the rows a writer can grow; an id met again after it was
// forgotten is asked for again.  A schema the last walk of a parked message named is pinned
// (FPin) and stays off the list, so a record that names more unknown schemas than
// max_schema_miss keeps them all until it goes out.  A schema that settles (FSchema.settling)
// stays off the list too, since SchemaSettle reads it after the delivery.  The caller holds
// SCHEMA: it stays, so a max_schema_miss of 0 keeps one unknown schema.
static void SchemaUnknownList(lib_x2cli::FSchema &schema) {
    lib_x2cli::zd_schema_unknown_Remove(schema);
    if (lib_x2cli::zd_pin_EmptyQ(schema) && !schema.settling) {
        lib_x2cli::zd_schema_unknown_Insert(schema);
    }
    while (lib_x2cli::zd_schema_unknown_N() > i32(lib_x2cli::_db.max_schema_miss)
           && lib_x2cli::zd_schema_unknown_First() != &schema) {
        lib_x2cli::_db.trace.n_schema_evict++;
        lib_x2cli::schema_Delete(*lib_x2cli::zd_schema_unknown_First());
    }
}

// Keep SCHEMA, just settled unknown, and stamp the time (SchemaUnknownList).
static void SchemaUnknownKeep(lib_x2cli::FSchema &schema) {
    schema.unknown_at = algo::CurrUnTime();
    SchemaUnknownList(schema);
}

// Pin SCHEMA for PARKED, whose walk names it, so it is not forgotten while PARKED waits.
static void SchemaPin(lib_x2cli::FParked &parked, lib_x2cli::FSchema &schema) {
    lib_x2cli::FPin &pin = lib_x2cli::pin_Alloc();
    pin.p_parked = &parked;
    pin.p_schema = &schema;
    vrfy_(lib_x2cli::pin_XrefMaybe(pin));
    lib_x2cli::zd_schema_unknown_Remove(schema);
}

// Drop the N oldest pins of PARKED, those of a walk before the last.  An unknown schema that
// no parked message pins any more goes back on the list of unknown schemas.
static void ParkedUnpin(lib_x2cli::FParked &parked, i32 n) {
    for (i32 i = 0; i < n; i++) {
        lib_x2cli::FPin &pin = *lib_x2cli::zd_pin_First(parked);
        lib_x2cli::FSchema &schema = *pin.p_schema;
        lib_x2cli::pin_Delete(pin);
        if (lib_x2cli::zd_pin_EmptyQ(schema) && schema.state == lib_x2cli_Schemastate_unknown) {
            SchemaUnknownList(schema);
        }
    }
}

// Ask /sys/schema for SCHEMA now.  It settles unknown with no answer when the gateway
// refused this client /sys/schema, or when max_schema_miss queries are already out, which
// SchemaGet and SchemaMiss let happen only while max_schema_miss is 0 (SchemaFullQ).
static void SchemaAsk(lib_x2cli::FSchema &schema) {
    bool full = lib_x2cli::zd_schema_ask_N() + lib_x2cli::zd_schema_asked_N() >= i32(lib_x2cli::_db.max_schema_miss);
    lib_x2cli::zd_schema_unknown_Remove(schema);
    schema.state = lib_x2cli::_db.schema_refused || full ? lib_x2cli_Schemastate_unknown : lib_x2cli_Schemastate_ask;
    schema.answered = false;
    if (schema.state == lib_x2cli_Schemastate_ask) {
        lib_x2cli::zd_schema_ask_Insert(schema);
        SchemaAskDrain();
    } else {
        SchemaUnknownKeep(schema);
    }
}

// Return whether SCHEMA, unknown, settled so long ago for a record that arrived at SINCE that
// a walk of the record asks for it again: it settled before SINCE, and a second ago or more.
// A schema that settled while the record waited is the answer to the record's own query, so
// each schema is asked again at most once for a record, and its walk ends.
static bool StaleQ(lib_x2cli::FSchema &schema, algo::UnTime since) {
    return schema.state == lib_x2cli_Schemastate_unknown && schema.unknown_at < since
        && algo::CurrUnTime() >= schema.unknown_at + algo::UnDiffSecs(1.0);
}

// Return the schema with id ID, creating it when no record named it before.  A new schema is
// asked for at once (SchemaAsk).  A schema that settled unknown with no answer (its query
// was not sent, failed or expired) is asked for again when a record that arrived at SINCE
// names it (StaleQ), unless /sys/schema was refused; one the gateway answered unknown stays
// so.  A schema to ask for while max_schema_miss queries are out returns NULL and sets ROOM,
// and gets no row.  APPTYPE is as for SchemaFind.
static lib_x2cli::FSchema *SchemaGet(x2::SchemaId id, u32 apptype, bool &room, algo::UnTime since) {
    lib_x2cli::FSchema *ret = lib_x2cli::ind_schema_Find(id);
    bool again = ret && !ret->answered && !lib_x2cli::_db.schema_refused && StaleQ(*ret, since);
    bool ask = !ret || again;
    bool wait = ask && SchemaFullQ();
    lib_x2cli::_db.trace.n_schema_ask_full += wait;
    room = room || wait;
    ret = wait ? NULL : &SchemaFind(id, apptype);
    if (ask && !wait) {
        SchemaAsk(*ret);
    }
    return ret;
}

// Return whether SCHEMA, NULL when it waits for room, has settled.
static bool SettledQ(lib_x2cli::FSchema *schema) {
    return schema && (schema->state == lib_x2cli_Schemastate_known || schema->state == lib_x2cli_Schemastate_unknown);
}

// Return SCHEMA, pinned for PINNER when both are set (SchemaPin).
static lib_x2cli::FSchema *SchemaPinMaybe(lib_x2cli::FParked *pinner, lib_x2cli::FSchema *schema) {
    if (pinner && schema) {
        SchemaPin(*pinner, *schema);
    }
    return schema;
}

// Return the first schema a message of record MSG names that has not arrived yet, or NULL
// when every schema it needs is settled or waits for room, which sets ROOM.  Every schema a
// message names is asked for while there is room, so a later one is on its way too.  An avro
// body and an app's openacr message wait; a protobuf body is not decoded, so it does not wait.
// PINNER, when not NULL, is the parked message the walk is of: it pins every schema the walk
// names, so none of them is forgotten before the record goes out (SchemaUnknownList).  SINCE
// is when the record arrived (StaleQ).
static lib_x2cli::FSchema *SchemaMiss(x2::Txnmsg &msg, bool &room, lib_x2cli::FParked *pinner, algo::UnTime since) {
    lib_x2cli::FSchema *ret = NULL;
    ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
        ams::MsgHeader *leaf = &lib_x2cli::OutermostMsg(payload);
        x2::AvroMsg *avro = x2::AvroMsg_Castdown(*leaf);
        u32 apptype = !avro ? lib_x2cli::AppmsgClusterType(*leaf) : 0;
        if (avro) {
            lib_x2cli::FSchema *schema = SchemaPinMaybe(pinner, SchemaGet(avro->schema, 0, room, since));
            ret = ret || !schema || SettledQ(schema) ? ret : schema;
        } else if (apptype != 0) {
            // an app's message waits for the record of its type number, then for the layout that
            // record names
            lib_x2cli::FSchema *record = SchemaPinMaybe(pinner, SchemaGet(lib_x2prot::GetAppmsgSchemaId(apptype), apptype, room, since));
            // A number is known once its record is acked, but a reader's key query can reach a
            // committer that lacks the record.  Ask again when a later record meets it (StaleQ).
            bool again = record && StaleQ(*record, since);
            bool full = again && SchemaFullQ();
            room = room || full;
            if (again && !full) {
                SchemaAsk(*record);
            }
            bool known = record && record->state == lib_x2cli_Schemastate_known;
            lib_x2cli::FSchema *layout = known ? SchemaPinMaybe(pinner, SchemaGet(record->layout_id, 0, room, since)) : NULL;
            lib_x2cli::FSchema *miss = record && !SettledQ(record) ? record : (layout && !SettledQ(layout) ? layout : NULL);
            ret = ret ? ret : miss;
        }
    }ind_end;
    return ret;
}

// Return the first schema that MSG, a message the app is handed, needs and that has not
// arrived yet, or NULL when it needs none.  A read record needs the schemas its own messages
// name.  A query answer, an x2.GUQueryRecMsg, needs those of every record it carries.  Any
// other message needs none.  ROOM, PINNER and SINCE are as for SchemaMiss.
static lib_x2cli::FSchema *ParkedMiss(ams::MsgHeader &msg, bool &room, lib_x2cli::FParked *pinner, algo::UnTime since) {
    lib_x2cli::FSchema *ret = NULL;
    x2::Txnmsg *txnmsg = x2::Txnmsg_Castdown(msg);
    x2::GUQueryRecMsg *answer = x2::GUQueryRecMsg_Castdown(msg);
    if (txnmsg) {
        ret = SchemaMiss(*txnmsg, room, pinner, since);
    } else if (answer) {
        ind_beg(x2::GUQueryRecMsg_rec_curs, rec, *answer) {
            x2::Txnmsg *rectxn = x2::Txnmsg_Castdown(rec);
            lib_x2cli::FSchema *miss = rectxn ? SchemaMiss(*rectxn, room, pinner, since) : NULL;
            ret = ret ? ret : miss;
        }ind_end;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the key of the park a message for stream STREAM is parked on: the stream's own, or
// the one park of an in-order reader.
static x2::StreamId ParkKey(x2::StreamId stream) {
    return lib_x2cli::_db.merged ? x2::StreamId() : stream;
}

// Return the stream whose read record MSG belongs to: the axis of the record a read the
// library carries is on, or its user stream when no such read is.
static x2::StreamId ReadStream(x2::Txnmsg &msg) {
    x2::StreamId axis[3] = {x2::StreamOf(msg.stream_id), x2::PartOf(msg.stream_id), x2::LaneOf(msg.stream_id)};
    x2::StreamId ret = axis[0];
    bool found = false;
    for (int i = 0; i < 3; i++) {
        lib_x2cli::FOpenstream *os = lib_x2cli::ind_openstream_Find(axis[i]);
        if (!found && os && os->fetch_req != x2::RequestId()) {
            ret = axis[i];
            found = true;
        }
    }
    return ret;
}

// Park a copy of MSG, which arrived at ARRIVED_AT, on PARK, behind every message already on it.
static void ParkMsg(lib_x2cli::FPark &park, ams::MsgHeader &msg, algo::UnTime arrived_at) {
    lib_x2cli::FParked &parked = lib_x2cli::parked_Alloc();
    parked.p_park = &park;
    parked.arrived_at = arrived_at;
    ary_Addary(parked.msg, algo::memptr((u8*)&msg, msg.length));
    vrfy_(lib_x2cli::parked_XrefMaybe(parked));
    lib_x2cli::_db.trace.n_park++;
}

// Make PARK wait for MISS, delivered when that schema settles, or with MISS NULL for room,
// delivered when a key query settles (SchemaRoomDrain).
static void ParkHold(lib_x2cli::FPark &park, lib_x2cli::FSchema *miss) {
    park.p_wait = miss;
    if (miss) {
        lib_x2cli::zd_wait_Insert(*miss, park);
    } else {
        lib_x2cli::zd_park_room_Insert(park);
    }
}

// Hand the app the messages parked on PARK in order, up to the first record that needs a
// schema still missing, and make the park wait for that schema.  A park that empties is
// deleted.  Each message goes out on the connection its stream is open on, as on arrival.
// The walk of a message pins the schemas it names before it unpins those of its walk
// before, so a schema both walks name is never forgotten in between.
static void ParkDeliver(lib_x2cli::FPark &park) {
    bool wait = false;
    while (!wait && !lib_x2cli::zd_parked_EmptyQ(park)) {
        lib_x2cli::FParked &parked = *lib_x2cli::zd_parked_First(park);
        ams::MsgHeader &msg = *(ams::MsgHeader*)parked.msg.ary_elems;
        bool room = false;
        i32 nold = lib_x2cli::zd_pin_N(parked);
        lib_x2cli::FSchema *miss = ParkedMiss(msg, room, &parked, parked.arrived_at);
        ParkedUnpin(parked, nold);
        if (miss || room) {
            ParkHold(park, miss);
            wait = true;
        } else {
            lib_x2cli::FConn *saved = lib_x2cli::_db.cur_conn;
            lib_x2cli::FConn *conn = park.stream_id.value ? lib_x2cli::StreamConn(park.stream_id) : NULL;
            lib_x2cli::_db.cur_conn = conn ? conn : lib_x2cli::MainConn();
            lib_x2cli::AppTell(msg);
            lib_x2cli::_db.cur_conn = saved;
            ParkedUnpin(parked, lib_x2cli::zd_pin_N(parked));
            lib_x2cli::parked_Delete(parked);
        }
    }
    if (!wait) {
        lib_x2cli::park_Delete(park);
    }
}

// Deliver the parks that wait for room, oldest first, while fewer than max_schema_miss key
// queries are out or queued; a park whose message still finds no room waits again.
static void SchemaRoomDrain() {
    while (!lib_x2cli::zd_park_room_EmptyQ() && !SchemaFullQ()) {
        ParkDeliver(*lib_x2cli::zd_park_room_RemoveFirst());
    }
}

// Settle SCHEMA in STATE, known or unknown: it leaves the ask lists, every park that
// waited for it is delivered, and so are the parks that wait for the room it frees.  An unknown schema takes its settle time before the delivery, so
// SchemaMiss reads it settled for a second and no park waits on it again inside the loop.
// While the parks go out, SCHEMA is settling and stays off the list of unknown schemas, so no
// eviction in the delivery deletes it; the list takes it after the delivery.
static void SchemaSettle(lib_x2cli::FSchema &schema, lib_x2cli::Schemastate state, bool answered) {
    schema.state = state;
    schema.answered = answered;
    if (state == lib_x2cli_Schemastate_unknown) {
        schema.unknown_at = algo::CurrUnTime();
    }
    SchemaReqSet(schema, x2::RequestId());
    schema.conn = "";
    lib_x2cli::zd_schema_ask_Remove(schema);
    lib_x2cli::zd_schema_asked_Remove(schema);
    lib_x2cli::zd_schema_unknown_Remove(schema);
    schema.settling = true;
    while (lib_x2cli::FPark *park = lib_x2cli::zd_wait_RemoveFirst(schema)) {
        park->p_wait = NULL;
        ParkDeliver(*park);
    }
    schema.settling = false;
    if (state == lib_x2cli_Schemastate_unknown) {
        SchemaUnknownKeep(schema);
    }
    SchemaRoomDrain();
}

// Settle SCHEMA, whose key query is out past schema_wait_sec, unknown with no answer: the
// parks that wait for it or for its room go on, and a record that arrives later asks again
// (SchemaGet).  The query's late answer, end or error stays the loader's by its
// request id (SchemaReqQ).
static void SchemaExpire(lib_x2cli::FSchema &schema) {
    lib_x2cli::_db.trace.n_schema_expire++;
    prerr(lib_x2cli::_db.cmdline.procname << ".schema_expire"
          << Keyval("schema", schema.schema_id)
          << Keyval("wait_sec", lib_x2cli::_db.schema_wait_sec)
          << Keyval("comment", "no answer to the key query; a record that names the schema asks again"));
    SchemaSettle(schema, lib_x2cli_Schemastate_unknown, false);
}

// Step (InlineRecur, each second while a key query is out; SchemaAskDrain arms it by the
// insert into zd_schema_asked): expire each query out past schema_wait_sec, the oldest first.
// A schema_wait_sec of 0 expires none.  zd_schema_asked holds the queries in the order they
// went out, so the pass stops at the first one still in time.  Cost: one call per query
// expired, then one compare.
void lib_x2cli::zd_schema_asked_Step() {
    algo::UnTime limit = algo::CurrUnTime() - algo::UnDiffSecs(double(_db.schema_wait_sec));
    while (_db.schema_wait_sec > 0 && zd_schema_asked_First() && zd_schema_asked_First()->asked_at <= limit) {
        SchemaExpire(*zd_schema_asked_First());
    }
}

// Learn MSG, the /sys/schema record of the type number APPTYPE: an x2.SsimMsg of the
// x2db.appmsg row that names the layout the office gave the number.  The record settles
// known, and the layout it names is asked for next.  A record that names another number, or
// no row, settles the number unknown.
static void AppmsgLearn(u32 apptype, x2::KeyedMsg &msg) {
    ams::MsgHeader *inner = !x2::del_Get(msg.flags) ? lib_x2cli::UnwrapMsg(Castbase(msg)) : NULL;
    x2::SsimMsg *ssim = inner ? x2::SsimMsg_Castdown(*inner) : NULL;
    x2db::Appmsg row;
    bool read = ssim && x2db::Appmsg_ReadStrptrMaybe(row, data_Getary(*ssim)) && row.type == apptype;
    // a record the snapshot brings before any record named the number is learned here, so it
    // is never asked for
    lib_x2cli::FSchema &record = SchemaFind(lib_x2prot::GetAppmsgSchemaId(apptype), apptype);
    if (read) {
        record.layout_id = row.appmsg;
        SchemaSettle(record, lib_x2cli_Schemastate_known, true);
    } else {
        SchemaSettle(record, lib_x2cli_Schemastate_unknown, true);
    }
}

// Settle the schema with id ID as unknown, when it is still being asked for: a key query
// that found nothing (ANSWERED), or failed.  An id /sys/schema does not hold now it never
// will, so an answered id is not asked for again; a failed query leaves the schema not
// answered, and SchemaGet asks again for a record that arrives later (StaleQ).
static void SchemaMissed(x2::SchemaId id, bool answered) {
    lib_x2cli::FSchema *schema = lib_x2cli::ind_schema_Find(id);
    if (schema && (schema->state == lib_x2cli_Schemastate_ask || schema->state == lib_x2cli_Schemastate_asked)) {
        lib_x2cli::_db.trace.n_schema_unknown++;
        prerr(lib_x2cli::_db.cmdline.procname << ".schema_unknown" << Keyval("schema", id));
        SchemaSettle(*schema, lib_x2cli_Schemastate_unknown, answered);
    }
}

// Load the openacr layout that MSG holds into SCHEMA, and return why its text does not
// parse, or an empty string.  The layout's gendb.msg row goes on SCHEMA, and each field row
// becomes a field of SCHEMA (zd_layoutfld).  The office takes a layout that names a field
// twice, and a reader reads the field by its first row, so a later row of the name is
// skipped.  A text that does not parse leaves SCHEMA with
// no layout, so its records' fields read as unparsed.
static tempstr LayoutLoad(lib_x2cli::FSchema &schema, x2::SchemaMsg &msg) {
    gendb::Msg layout;
    algo::strptr text = algo::memptr_ToStrptr(text_Getary(msg));
    tempstr ret(lib_x2prot::OpenacrMsgMaybe(name_Getary(msg), text, layout));
    bool first = true;
    ind_beg(algo::Line_curs, line, text) if (ch_N(ret) == 0 && ch_N(line) > 0) {
        gendb::Msgfield row;
        if (first) {
            // the gendb.msg row OpenacrMsgMaybe read
            first = false;
        } else if (!gendb::Msgfield_ReadStrptrMaybe(row, line)) {
            ret << "a row after the first is no gendb.msgfield row";
        } else if (gendb::msg_Get(row) != algo::strptr(layout.ctype)) {
            ret << "the row of " << row.msgfield << " lays out another ctype than " << layout.ctype;
        } else if (!lib_x2cli::ind_layoutfld_Find(schema, gendb::name_Get(row))) {
            lib_x2cli::FLayoutfld &fld = lib_x2cli::layoutfld_Alloc();
            lib_x2cli::layoutfld_CopyIn(fld, row);
            fld.schema_id = schema.schema_id;
            vrfy_(lib_x2cli::layoutfld_XrefMaybe(fld));
        }
    }ind_end;
    if (ch_N(ret) == 0) {
        schema.layout = layout;
    } else {
        lib_x2cli::zd_layoutfld_Cascdel(schema);
    }
    return ret;
}

// Load MSG, the schema /sys/schema holds under key ID, and settle the id.  A schema whose
// key is not the id of its own text is refused, because decoding with it would read every
// field wrong, and the id settles unknown.  A schema settles known whether or not its text
// parses; one that does not parse leaves its records' fields unparsed.  An id already
// known, or answered unknown, stays; an unknown that no answer settled (a key query that
// expired, failed or was not sent) takes the schema, since its record is the answer.
static void SchemaLearn(x2::SchemaId id, x2::SchemaMsg &msg) {
    // a schema the snapshot brings before any record named it is learned here, so it is never
    // asked for
    lib_x2cli::FSchema &schema = SchemaFind(id, 0);
    bool badid = !(lib_x2prot::GetSchemaId(msg) == id);
    bool settled = schema.state == lib_x2cli_Schemastate_known
        || (schema.state == lib_x2cli_Schemastate_unknown && schema.answered);
    if (badid) {
        lib_x2cli::_db.trace.n_schema_badid++;
        prerr(lib_x2cli::_db.cmdline.procname << ".schema_badid" << Keyval("schema", id) << Keyval("text_id", lib_x2prot::GetSchemaId(msg)));
    }
    cstring err;
    if (!settled && !badid && msg.kind == x2_Schemakind_avsc) {
        schema.c_avro = lib_avro::SchemaLoad(tempstr() << id, algo::memptr_ToStrptr(text_Getary(msg)), err);
    } else if (!settled && !badid && msg.kind == x2_Schemakind_openacr) {
        err << LayoutLoad(schema, msg);
    }
    if (ch_N(err) > 0) {
        lib_x2cli::_db.trace.n_schema_badtext++;
        prerr(lib_x2cli::_db.cmdline.procname << ".schema_badtext" << Keyval("schema", id) << Keyval("comment", err));
    }
    if (!settled) {
        SchemaSettle(schema, badid ? lib_x2cli_Schemastate_unknown : lib_x2cli_Schemastate_known, true);
    }
}

// -----------------------------------------------------------------------------

// Begin loading schemas the way LOAD says, for a client that reads records naming them.  The
// call opens /sys/schema for read under a request id of the library's own and returns; the
// open goes out at the control gateway's login when the client is not connected yet, and the
// app never sees its answers.  Under preload, the open's end sends a snapshot of /sys/schema.
// Call it once, after BeginConnect.  A checkpointing client is refused, because its input
// goes to the checkpoint layer as it arrives and cannot be parked.
void lib_x2cli::SchemaInit(x2::Schemaload load) {
    vrfy(!_db.c_ckpt, "lib_x2cli: a checkpointing client does not load schemas");
    _db.cmdline.schema = load;
    if (load != x2_Schemaload_none && !_db.c_schema_open) {
        x2::RequestId request_id = NextLibRequestId();
        OpenStream(request_id, x2::Openmode(x2_Openmode_read), 'A', "/sys/schema");
        _db.c_schema_open = ind_open_Find(request_id);
    }
}

// Return whether REQUEST_ID is a request of the schema loader's: the open of /sys/schema,
// its snapshot, or a key query, out or expired (KEY_QUERY_BASE).  The range of a metric's
// ids lies below it, so no metric's answer reads as a key query's.
bool lib_x2cli::SchemaReqQ(x2::RequestId request_id) {
    return (_db.c_schema_open && _db.c_schema_open->request_id == request_id)
        || (_db.schema_preload != x2::RequestId() && _db.schema_preload == request_id)
        || (request_id.value >= lib_x2cli::KEY_QUERY_BASE && request_id.value < lib_x2cli::KEY_QUERY_END);
}

// /sys/schema answered the loader's open with MSG, on its first login or after a lost
// connection: the queries waiting for it go out.
void lib_x2cli::SchemaOpenAnswer(x2::GUOpenStreamResponseMsg &msg) {
    _db.schema_stream_id = HandleStream(msg.stream_id);
    _db.withhold = true;
    SchemaAskDrain();
}

// The loader's open of /sys/schema ended.  Under preload, the first end sends the snapshot,
// whose records each settle a schema.  It is a warm-up: a record arriving before the
// snapshot asks for its schema as it would without.
void lib_x2cli::SchemaOpenEnd() {
    FConn *conn = _db.schema_stream_id.value ? StreamConn(_db.schema_stream_id) : NULL;
    _db.withhold = true;
    if (conn && _db.cmdline.schema == x2_Schemaload_preload && _db.schema_preload == x2::RequestId()) {
        _db.schema_preload = NextLibRequestId();
        algo::ByteAry buf;
        UGQueryIndexRecMsg_FmtByteAry(buf, _db.schema_preload, _db.schema_stream_id, algo::strptr(), 0, 0, 0, false, 0, algo::strptr());
        lib_x2cli::SendMsg(*conn, ary_Getary(buf));
    }
}

// An error from the gateway MSG, answering a request of the loader's.  A refused open of
// /sys/schema makes every id unknown from now on.  A failed key query makes its id unknown.
// A failed snapshot costs only the warm-up.
void lib_x2cli::SchemaError(x2::GUErrorMsg &msg) {
    _db.withhold = true;
    if (_db.c_schema_open && _db.c_schema_open->request_id == msg.request_id) {
        _db.schema_refused = true;
        while (FSchema *schema = zd_schema_ask_First()) {
            SchemaMissed(schema->schema_id, false);
        }
        while (FSchema *schema = zd_schema_asked_First()) {
            SchemaMissed(schema->schema_id, false);
        }
    } else {
        SchemaAskEnd(msg.request_id, false);
    }
}

// Read record MSG for the schema loader.  A record of /sys/schema answers a key query or the
// snapshot: each keyed SchemaMsg it holds settles its id, a tombstone settles its id unknown,
// and the app does not see it.  Any other record is parked when its stream's park holds
// messages already or when it names a schema still missing; otherwise the app reads it now.
// DELIVER is the message the app is handed for MSG: MSG itself for a read, and for an answer
// to a query the x2.GUQueryRecMsg that carries it, parked once for all the records it carries.
void lib_x2cli::SchemaRecord(x2::Txnmsg &msg, ams::MsgHeader &deliver) {
    if (_db.schema_stream_id.value && x2::StreamOf(msg.stream_id) == _db.schema_stream_id) {
        _db.withhold = true;
        ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
            x2::KeyedMsg *keyed = x2::KeyedMsg_Castdown(payload);
            x2::SchemaId id;
            u32 apptype = 0;
            if (keyed && lib_x2prot::AppmsgKeyMaybe(key_Getary(*keyed), apptype)) {
                AppmsgLearn(apptype, *keyed);
            } else if (keyed && x2::SchemaId_ReadStrptrMaybe(id, key_Getary(*keyed))) {
                ams::MsgHeader *inner = UnwrapMsg(Castbase(*keyed));
                x2::SchemaMsg *schemamsg = inner && !x2::del_Get(keyed->flags) ? x2::SchemaMsg_Castdown(*inner) : NULL;
                if (schemamsg) {
                    SchemaLearn(id, *schemamsg);
                } else {
                    SchemaMissed(id, true);
                }
            }
        }ind_end;
    } else {
        x2::StreamId key = ParkKey(ReadStream(msg));
        FPark *park = ind_park_Find(key);
        // a message parked behind others still asks for what it needs, so its schemas are on their
        // way when the park reaches it
        bool room = false;
        algo::UnTime now = algo::CurrUnTime();
        FSchema *miss = ParkedMiss(deliver, room, NULL, now);
        if (!park && (miss || room)) {
            park = &park_Alloc();
            park->stream_id = key;
            vrfy_(park_XrefMaybe(*park));
            ParkHold(*park, miss);
        }
        if (park) {
            ParkMsg(*park, deliver, now);
            _db.withhold = true;
        }
    }
}

// Queue the end-of-request MSG of the read the library carries on stream STREAM behind the
// records parked for that stream, so the app does not end the read before it has them.
void lib_x2cli::SchemaReadEnd(x2::StreamId stream, x2::GUEndRequestMsg &msg) {
    if (FPark *park = ind_park_Find(ParkKey(stream))) {
        ParkMsg(*park, Castbase(msg), algo::CurrUnTime());
        _db.withhold = true;
    }
}

// Queue the end-of-request MSG of a key or key range query behind the answer to that query
// that the loader parked, and return whether it did.  The answer, an x2.GUQueryRecMsg, parks
// while its layout is asked for, and the query's end arrives right behind it.  An app takes
// the end as "the query is complete", so an end handed over at once would lose the parked
// answer.  A query is not one of the reads the library carries, so SchemaReadEnd does not see
// it; the answer names the query by request id, and that finds its park.
bool lib_x2cli::SchemaQueryEnd(x2::GUEndRequestMsg &msg) {
    FPark *found = NULL;
    ind_beg(_db_zd_park_curs, park, _db) if (!found) {
        ind_beg(park_zd_parked_curs, parked, park) {
            x2::GUQueryRecMsg *rec = x2::GUQueryRecMsg_Castdown(*(ams::MsgHeader*)parked.msg.ary_elems);
            found = !found && rec && rec->request_id == msg.request_id ? &park : found;
        }ind_end;
    }ind_end;
    if (found) {
        ParkMsg(*found, Castbase(msg), algo::CurrUnTime());
        _db.withhold = true;
    }
    return found != NULL;
}

// The key query REQUEST_ID of the loader ended.  An answer arrives ahead of its end, so a
// schema it asked for that is still asked found nothing under its key, and it settles
// unknown: ANSWERED for an end the gateway sent, not for a query that failed.  A gateway
// may end a key query with no record, and without this the records parked behind the
// schema would wait for good.  The end or error of an expired query finds no schema.
void lib_x2cli::SchemaAskEnd(x2::RequestId request_id, bool answered) {
    lib_x2cli::FSchema *found = lib_x2cli::ind_schema_req_Find(request_id);
    if (found) {
        SchemaMissed(found->schema_id, answered);
    }
}

// The connection CONN was lost.  A key query out on it is answered nowhere, so each such
// query goes back on zd_schema_ask and is sent again: at once when /sys/schema is still open
// on a connection, or by the answer to its re-open.  A query out on another connection stays
// out under its request id, because its answer and end still arrive there, and the row lets
// SchemaAskEnd find the schema (ind_schema_req); the range of the request id alone keeps
// the answer from the app (SchemaReqQ).
void lib_x2cli::SchemaConnLost(algo::strptr conn) {
    ind_beg(_db_zd_schema_asked_delcurs, lost, _db) if (lost.conn == conn) {
        zd_schema_asked_Remove(lost);
        lost.state = lib_x2cli_Schemastate_ask;
        SchemaReqSet(lost, x2::RequestId());
        lost.conn = "";
        zd_schema_ask_Insert(lost);
    }ind_end;
    SchemaAskDrain();
}

// -----------------------------------------------------------------------------

// A key query of the loader's found nothing: MSG is a keyed message with no payload, a
// tombstone naming the key.  When the key is an id the loader is asking for, the id is
// unknown.
void lib_x2cli::SchemaKeyMiss(x2::KeyedMsg &msg) {
    x2::SchemaId id;
    u32 apptype = 0;
    if (lib_x2prot::AppmsgKeyMaybe(key_Getary(msg), apptype)) {
        id = lib_x2prot::GetAppmsgSchemaId(apptype);
    } else {
        x2::SchemaId_ReadStrptrMaybe(id, key_Getary(msg));
    }
    FSchema *schema = ind_schema_Find(id);
    if (schema && schema->state == lib_x2cli_Schemastate_asked) {
        _db.withhold = true;
        SchemaMissed(id, true);
    }
}

// The head of a snapshot answer MSG.  The loader's snapshot of /sys/schema is its own, and
// the app does not see it.
void lib_x2cli::In_Indexrec(x2::Indexrec &msg) {
    if (SchemaReqQ(msg.request_id)) {
        _db.withhold = true;
    }
}

// One record of a query answer MSG, stamped with the request it answers.  An answer to a
// query of the schema loader's is the loader's: its record settles the schemas it names, and
// the app does not see it.  A record answering the app's query advances no read, because a
// query names no position, and it is checked for a schema still missing like any record, so
// the app is handed MSG now or once the schema is learned.
void lib_x2cli::In_GUQueryRecMsg(x2::GUQueryRecMsg &msg) {
    bool mine = SchemaReqQ(msg.request_id);
    // an answer to a key query the library aborted, from the gateway that carries the abort,
    // is the library's (ReadRelease)
    bool aborted = lib_x2cli::AbortFind(msg.request_id) != NULL;
    bool judged = false;
    ind_beg(x2::GUQueryRecMsg_rec_curs, rec, msg) {
        x2::Txnmsg *txnmsg = x2::Txnmsg_Castdown(rec);
        x2::KeyedMsg *miss = x2::KeyedMsg_Castdown(rec);
        bool schema = txnmsg && _db.schema_stream_id.value && x2::StreamOf(txnmsg->stream_id) == _db.schema_stream_id;
        if (txnmsg && _db.cmdline.schema != x2_Schemaload_none && (schema || !judged)) {
            // a record of /sys/schema settles what it holds; the app's answer is judged and parked once,
            // for all of its records
            SchemaRecord(*txnmsg, Castbase(msg));
            judged = judged || !schema;
        } else if (miss && mine) {
            SchemaKeyMiss(*miss);
        }
    }ind_end;
    if (mine || aborted) {
        _db.withhold = true;
    }
}
