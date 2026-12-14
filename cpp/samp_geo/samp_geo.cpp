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
// Target: samp_geo (exe) -- Sample geofence userproc: vehicle positions into a keyed change stream for Postgres and Redis
// Exceptions: yes
// Source: cpp/samp_geo/samp_geo.cpp
//
// samp_geo reads vehicle positions and writes the table of where each vehicle is, as a
// change stream.  A position is a JSON object, published by an MQTT client as an x2.RawMsg,
// naming a vehicle, its time, a latitude and a longitude.  The reader keeps one fact per
// vehicle: the geofence its last position fell in.
// The output is in x2cdc's format, so a Postgres subscriber applies it with a stock CREATE
// SUBSCRIPTION.  Each position becomes one source transaction: the vehicle's row, an alert
// row for each geofence it left or entered, a delivery row when it completes a trip, and a
// srcpos row that ends it.  The schema rows come first.  Every row is keyed by table and primary key (public.vehicle:<id>), so the
// same stream with a keyed index is a key-value store and a RESP GET answers with the row;
// hence the default output /public/imdb, the stream RESP keeps its keys on.
// Every output record is a function of the input records in stream order: the transaction's
// source position is the input position and its commit time the position's event time, so
// nothing reads the wall clock.  The program runs as a native-api userproc with a
// checkpoint, like samp_agg, and a restart writes the same records at the same positions as
// an uninterrupted run, which the Postgres subscriber depends on since it names its place
// by position.  The output has one writer: a record another writer appended would take the
// position of the reader's next row, and the restart gate would drop that row as a duplicate.
//
// A trip is one drive of a vehicle to the zone its positions name as "to", and those
// positions carry its key as "trip" and the time its delivery is due as "due".  The reader
// writes one public.delivery row per trip, keyed by the trip: the first position of the trip
// that falls in its zone writes the row, and the vehicle's state names the trip from then on,
// so a later position of that trip (a vehicle that leaves the zone and returns, a position
// sent twice) writes none.  A zone the vehicle crosses on its way writes alerts and no
// delivery.  The rule holds while each vehicle's positions arrive in trip order, which one
// MQTT publisher per fleet gives.

#include "include/algo.h"
#include "include/samp_geo.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"
#include "include/lib_json.h"

// Return the distance in meters from (LAT0,LON0) to (LAT1,LON1), in degrees, by an
// equirectangular approximation, which a geofence of a few kilometers needs no better than.
static double GetDistanceM(double lat0, double lon0, double lat1, double lon1) {
    double rad = M_PI / 180.0;
    double dx = (lon1 - lon0) * rad * cos((lat0 + lat1) * 0.5 * rad);
    double dy = (lat1 - lat0) * rad;
    return 6371000.0 * sqrt(dx * dx + dy * dy);
}

// Return the name of the first zone containing (LAT,LON), in -zone order, or empty.
static algo::strptr FindZone(double lat, double lon) {
    algo::strptr ret;
    ind_beg(samp_geo::_db_zone_curs, zone, samp_geo::_db) {
        if (ch_N(ret) == 0 && GetDistanceM(zone.lat, zone.lon, lat, lon) <= zone.radius_m) {
            ret = zone.zone;
        }
    }ind_end;
    return ret;
}

// Create a zone from SPEC, "name,lat,lon,radius_m".  A spec that does not parse is a launch
// mistake and ends the run.
static void AddZone(algo::strptr spec) {
    samp_geo::FZone &zone = samp_geo::zone_Alloc();
    zone.zone = Pathcomp(spec, ",LL");
    algo::strptr rest = Pathcomp(spec, ",LR");
    bool ok = ch_N(zone.zone) > 0;
    ok = ok && double_ReadStrptrMaybe(zone.lat, Pathcomp(rest, ",LL"));
    rest = Pathcomp(rest, ",LR");
    ok = ok && double_ReadStrptrMaybe(zone.lon, Pathcomp(rest, ",LL"));
    ok = ok && double_ReadStrptrMaybe(zone.radius_m, Pathcomp(rest, ",LR"));
    vrfy(ok, tempstr() << "samp_geo.bad_zone" << Keyval("zone", spec) << Keyval("expected", "name,lat,lon,radius_m"));
    vrfy_(samp_geo::zone_XrefMaybe(zone));
}

// Append ssim attribute NAME with D printed to six decimals (about ten centimeters) to OUT.
static void AddCoord(algo::cstring &out, algo::strptr name, double d) {
    out << "  " << name << ":";
    algo::double_PrintPrec(d, out, 6, true, false);
}

// Publish one row, DATA with VERB, at the output's next position.
static void EmitRow(x2::SsimVerb verb, algo::strptr data) {
    algo::ByteAry &buf = samp_geo::_db.rowbuf;
    ary_RemoveAll(buf);
    x2::SsimMsg_FmtAlloc(ary_GetAlloc(buf), verb, data);
    lib_x2cli::CkptEmit(samp_geo::_db.c_out, (ams::MsgHeader*)buf.ary_elems);
}

// Publish the schema row of column NAME of TABLE, of source type TYPOID, part of the key when
// KEY, at RANK in the column order.
static void EmitColumn(algo::strptr table, algo::strptr name, u32 typoid, bool key, i32 rank) {
    x2::CdcColumn column;
    column.column = tempstr() << table << "/" << name;
    column.typoid = typoid;
    column.key = key;
    column.rank = rank;
    EmitRow(x2::SsimVerb(x2_SsimVerb_replace), tempstr() << column);
}

// Publish the schema of the four tables the stream carries: public.zone (a row per -zone),
// public.vehicle (a row per vehicle), public.alert (a row per geofence crossed) and
// public.delivery (a row per trip completed), and after the zone schema one public.zone row per zone, so a reader takes the zones that the
// vehicle rows name from the stream itself.  The type oids are Postgres's int4 (23), int8
// (20), float8 (701) and text (25).
static void EmitSchema() {
    x2::CdcTable zone_table;
    zone_table.table = "public.zone";
    EmitRow(x2::SsimVerb(x2_SsimVerb_replace), tempstr() << zone_table);
    EmitColumn("public.zone", "zone", 25, true, 0);
    EmitColumn("public.zone", "lat", 701, false, 1);
    EmitColumn("public.zone", "lon", 701, false, 2);
    EmitColumn("public.zone", "radius_m", 701, false, 3);
    ind_beg(samp_geo::_db_zone_curs, zone, samp_geo::_db) {
        tempstr data;
        data << "public.zone" << Keyval("zone", zone.zone);
        AddCoord(data, "lat", zone.lat);
        AddCoord(data, "lon", zone.lon);
        AddCoord(data, "radius_m", zone.radius_m);
        EmitRow(x2::SsimVerb(x2_SsimVerb_insert), data);
    }ind_end;
    x2::CdcTable vehicle;
    vehicle.table = "public.vehicle";
    EmitRow(x2::SsimVerb(x2_SsimVerb_replace), tempstr() << vehicle);
    EmitColumn("public.vehicle", "id", 23, true, 0);
    EmitColumn("public.vehicle", "lat", 701, false, 1);
    EmitColumn("public.vehicle", "lon", 701, false, 2);
    EmitColumn("public.vehicle", "zone", 25, false, 3);
    EmitColumn("public.vehicle", "time_ms", 20, false, 4);
    x2::CdcTable alert;
    alert.table = "public.alert";
    EmitRow(x2::SsimVerb(x2_SsimVerb_replace), tempstr() << alert);
    EmitColumn("public.alert", "id", 20, true, 0);
    EmitColumn("public.alert", "vehicle", 23, false, 1);
    EmitColumn("public.alert", "zone", 25, false, 2);
    EmitColumn("public.alert", "kind", 25, false, 3);
    EmitColumn("public.alert", "time_ms", 20, false, 4);
    x2::CdcTable delivery;
    delivery.table = "public.delivery";
    EmitRow(x2::SsimVerb(x2_SsimVerb_replace), tempstr() << delivery);
    EmitColumn("public.delivery", "trip", 25, true, 0);
    EmitColumn("public.delivery", "vehicle", 23, false, 1);
    EmitColumn("public.delivery", "zone", 25, false, 2);
    EmitColumn("public.delivery", "time_ms", 20, false, 3);
    EmitColumn("public.delivery", "due_ms", 20, false, 4);
}

// Publish an alert row saying VEHICLE crossed into or out of ZONE as KIND says, at TIME_MS.
// ID is the row's key, unique over the stream.
static void EmitAlert(u64 id, u32 vehicle, algo::strptr zone, algo::strptr kind, i64 time_ms) {
    tempstr data;
    data << "public.alert"
         << Keyval("id", id)
         << Keyval("vehicle", vehicle)
         << Keyval("zone", zone)
         << Keyval("kind", kind)
         << Keyval("time_ms", time_ms);
    EmitRow(x2::SsimVerb(x2_SsimVerb_insert), data);
}

// Publish the delivery row of TRIP: VEHICLE reached ZONE at TIME_MS, and was due at DUE_MS.
static void EmitDelivery(algo::strptr trip, u32 vehicle, algo::strptr zone, i64 time_ms, i64 due_ms) {
    tempstr data;
    data << "public.delivery"
         << Keyval("trip", trip)
         << Keyval("vehicle", vehicle)
         << Keyval("zone", zone)
         << Keyval("time_ms", time_ms)
         << Keyval("due_ms", due_ms);
    EmitRow(x2::SsimVerb(x2_SsimVerb_insert), data);
}

// h_ckpt_state hook: restore one vehicle from the snapshot a predecessor wrote.
static void CkptStateCb(samp_geo::FDb &, ams::MsgHeader &msg) {
    x2::RawMsg *rec = x2::RawMsg_Castdown(msg);
    samp_geo::Vehicle state;
    if (rec && samp_geo::Vehicle_ReadStrptrMaybe(state, algo::memptr_ToStrptr(data_Getary(*rec)))) {
        samp_geo::FVehicle &vehicle = samp_geo::vehicle_Alloc();
        vehicle_CopyIn(vehicle, state);
        vrfy_(samp_geo::vehicle_XrefMaybe(vehicle));
    }
}

// h_ckpt_snap hook: write the reader's state, one record per vehicle.
static void SnapCb(samp_geo::FDb &, lib_x2cli::FCkptstream &) {
    ind_beg(samp_geo::_db_vehicle_curs, vehicle, samp_geo::_db) {
        samp_geo::Vehicle state;
        vehicle_CopyOut(vehicle, state);
        algo::ByteAry rec;
        x2::RawMsg_FmtAlloc(ary_GetAlloc(rec), algo::strptr_ToMemptr(tempstr() << state));
        lib_x2cli::CkptPublishSnap((ams::MsgHeader*)rec.ary_elems);
    }ind_end;
    prlog("samp_geo.ckpt" << Keyval("nvehicle", samp_geo::ind_vehicle_N()));
}

// h_ckpt_input hook: read one position and write the transaction it causes.
//
// The record at input position P becomes source transaction P.  Its srcpos row states P plus
// one as the log position, since a Postgres subscriber reads two srcpos rows stating one
// position as a torn transaction and drops the rows between them.  An alert's key is twice
// P, plus one for an entry, so the exit and entry one position can cause have distinct keys.
//
// A vehicle's first row is an insert and every later one a replace.  A subscriber skips a
// replace of a row it does not hold, so a replace of a vehicle nobody inserted would be lost.
//
// A position that names a trip, falls in the zone the trip drives to, names a trip other
// than the vehicle's last delivered one, and comes after the position that delivered it
// writes the trip's delivery row.  A trip with no due time is due at the position's own
// time.  A rerun of samp_fleet with the same -t0_ms sends the same trips again, at times
// the vehicle passed; their rows exist already, and a second insert of one would stop a
// subscriber on the duplicate key.
//
// A record that is not a position (a time marker, or JSON naming no vehicle) writes
// nothing, which keeps the output a function of the input.
static void CkptInputCb(samp_geo::FDb &db, ams::MsgHeader &msg) {
    x2::RawMsg *rec = x2::RawMsg_Castdown(msg);
    lib_json::FParser parser;
    if (rec) {
        lib_json::JsonParse(parser, algo::memptr_ToStrptr(data_Getary(*rec)));
        lib_json::JsonParse(parser, "");
    }
    lib_json::FNode *root = rec ? parser.root_node : NULL;
    u32 id = 0;
    i64 time_ms = 0;
    double lat = 0;
    double lon = 0;
    bool ok = root != NULL;
    ok = ok && u32_ReadStrptrMaybe(id, lib_json::strptr_Get(root, "id"));
    ok = ok && i64_ReadStrptrMaybe(time_ms, lib_json::strptr_Get(root, "t"));
    ok = ok && double_ReadStrptrMaybe(lat, lib_json::strptr_Get(root, "lat"));
    ok = ok && double_ReadStrptrMaybe(lon, lib_json::strptr_Get(root, "lon"));
    u64 pos = lib_x2cli::CkptInputSeq();
    if (rec && !ok) {
        prerr("samp_geo.bad_position"
              <<Keyval("pos", pos)
              <<Keyval("comment", "a position is a JSON object with id, t, lat and lon"));
    } else if (ok) {
        if (samp_geo::ind_vehicle_N() == 0) {
            EmitSchema();
        }
        samp_geo::FVehicle *known = samp_geo::ind_vehicle_Find(id);
        samp_geo::FVehicle &vehicle = known ? *known : samp_geo::vehicle_Alloc();
        if (!known) {
            vehicle.id = id;
            vrfy_(samp_geo::vehicle_XrefMaybe(vehicle));
        }
        algo::strptr zone = FindZone(lat, lon);
        tempstr data;
        data << "public.vehicle" << Keyval("id", id);
        AddCoord(data, "lat", lat);
        AddCoord(data, "lon", lon);
        if (ch_N(zone) > 0) {
            data << Keyval("zone", zone);
        }
        data << Keyval("time_ms", time_ms);
        EmitRow(x2::SsimVerb(known ? x2_SsimVerb_replace : x2_SsimVerb_insert), data);
        if (vehicle.zone != zone && ch_N(vehicle.zone) > 0) {
            EmitAlert(pos * 2, id, vehicle.zone, "exit", time_ms);
        }
        if (vehicle.zone != zone && ch_N(zone) > 0) {
            EmitAlert(pos * 2 + 1, id, zone, "enter", time_ms);
        }
        vehicle.zone = zone;
        algo::strptr trip = lib_json::strptr_Get(root, "trip");
        i64 due_ms = time_ms;
        algo::strptr due = lib_json::strptr_Get(root, "due");
        if (ch_N(due) > 0) {
            (void)i64_ReadStrptrMaybe(due_ms, due);
        }
        if (ch_N(trip) > 0 && ch_N(zone) > 0 && zone == lib_json::strptr_Get(root, "to") && vehicle.trip != trip && time_ms > vehicle.trip_ms) {
            EmitDelivery(trip, id, zone, time_ms, due_ms);
            vehicle.trip = trip;
            vehicle.trip_ms = time_ms;
        }
        x2::CdcSrcpos srcpos;
        srcpos.srcpos = "samp_geo";
        srcpos.lsn = pos + 1;
        srcpos.xid = u32(pos);
        srcpos.time = algo::UnTime(time_ms * algo::UNTIME_PER_MSEC);
        EmitRow(x2::SsimVerb(x2_SsimVerb_replace), tempstr() << srcpos);
    }
    u32 every = db.cmdline.ckpt_every;
    if (every > 0 && (pos + 1) % every == 0) {
        lib_x2cli::CkptNow();
    }
}

// h_auth_ok hook: resume, which for a checkpointed client is one call.
static void AuthOkCb() {
    lib_x2cli::CkptBegin();
}

// Userproc entry point: read the zones from the command line, declare the reader's streams,
// bring up the native-api client, and let MainLoop drive the checkpoint sequence until killed.
void samp_geo::Main() {
    command::samp_geo &cmd = _db.cmdline;
    ind_beg(command::samp_geo_zone_curs, spec, cmd) {
        AddZone(spec);
    }ind_end;
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_geo";
    lib_x2cli::CkptInit(cmd.cut, cmd.snap);
    samp_geo::_db.c_out = ch_N(cmd.out) > 0 ? &lib_x2cli::CkptAddOutput(cmd.out) : NULL;
    lib_x2cli::CkptAddInput(cmd.in);
    lib_x2cli::h_ckpt_state_Set2(_db, CkptStateCb);
    lib_x2cli::h_ckpt_input_Set2(_db, CkptInputCb);
    lib_x2cli::h_ckpt_snap_Set2(_db, SnapCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::BeginConnect(cmd.proc);
    lib_ams::MetricStdEnable(&_db.trace, tempstr() << _db.trace);
    lib_ams::TracefldToMetric(&lib_x2cli::_db.trace, tempstr() << lib_x2cli::_db.trace);
    samp_geo::MainLoop();
}
