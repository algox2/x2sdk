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
// Target: samp_fleet (exe) -- Sample fleet telemetry: MQTT in; Kafka, Redis, Postgres and NATS out of one stream
// Exceptions: yes
// Source: cpp/samp_fleet/samp_fleet.cpp
//
// samp_fleet stands up a vehicle-tracking backend in which one stream is read and written by
// five client ecosystems with no bridge code.  Vehicles publish positions over MQTT to
// /public/fleet/pos.  A Kafka consumer reads it as topic public.fleet.pos, and a browser
// reads it over NATS.  One userproc, samp_geo, reads it with a checkpoint and writes the
// table of where each vehicle is to /public/imdb as a keyed change stream, which a Postgres
// database subscribes to with CREATE SUBSCRIPTION and redis-cli reads with GET.
// -start brings up a cluster, creates the streams, launches samp_geo under a named session
// called fleet, and prints a command line per protocol with the ports this cluster chose.
// -sim is the vehicles: it prints positions as JSON lines, paced at -rate, for
// mosquitto_pub -l.  The simulator is deterministic from -t0_ms.
// The fleet is a local courier's: the vehicles are its vans, which drive trips from the
// depot to a delivery area and back.  Each position of a trip to an area names the trip
// and the time its delivery is due, and samp_geo writes one public.delivery row per trip.

#include "include/algo.h"
#include "include/samp_fleet.h"
#include "include/lib_json.h"
#include "include/gen/atfdb_gen.h"
#include "include/gen/atfdb_gen.inl.h"

// Center of the simulated city, lower Manhattan, in degrees.
static const double fleet_lat = 40.7128;
static const double fleet_lon = -74.0060;

// The simulated city's streets.  One street runs east-west every
// fleet_block_m meters north of the center, and one runs north-south every
// fleet_block_m meters east of it, out to fleet_edge_m meters each way.  The
// samp_fleet page draws the same grid, so its vehicles drive on its streets.
static const double fleet_block_m = 200.0;
static const double fleet_edge_m = 1600.0;

// Directory holding the fleet's cluster instance: -initdir, or else a directory
// of the fleet's own under run/, so -start never removes an instance it did
// not create.
static tempstr RunDir() {
    tempstr ret;
    if (ch_N(samp_fleet::_db.cmdline.initdir)) {
        ret << samp_fleet::_db.cmdline.initdir;
    } else {
        ret << "run/public/fleet." << samp_fleet::_db.cmdline.env;
    }
    return ret;
}

// Return the supervisor's proc name for the environment -env names.
static tempstr GetProcName() {
    return tempstr() << samp_fleet::_db.cmdline.env << ".x2sup-0-0";
}

// Wait up to a minute for x2sup to print READY_FOR_TEST, which the node-0 supervisor prints
// once every node is testable, and return whether it did.
static bool WaitReady() {
    tempstr logfile = DirFileJoin(RunDir(), tempstr() << GetProcName() << ".log");
    bool ready = algo::WaitFileLine(logfile, "READY_FOR_TEST", algo::UnDiffSecs(60));
    prlog("samp_fleet.wait_ready" << Keyval("success", ready));
    return ready;
}

// Run shell command CMD and return whether it exited 0.
static bool Run(strptr cmd) {
    verblog("samp_fleet.run" << Keyval("cmd", cmd));
    int rc = SysCmd(cmd, FailokQ(true), DryrunQ(false));
    if (rc != 0) {
        prlog("samp_fleet.error" << Keyval("cmd", cmd) << Keyval("rc", rc));
    }
    return rc == 0;
}

// Feed SCRIPT to x2cli as root and return whether every verb succeeded.  The output goes to
// LOGNAME in the rundir.
static bool RunScript(strptr script, strptr logname) {
    command::x2cli x2cli;
    x2cli.r = true;
    x2cli.gw = "first";
    x2cli.conn_max_retry = 0;
    tempstr cmd;
    cmd << "echo " << algo::strptr_ToBash(script) << " | " << command::x2cli_ToCmdline(x2cli)
        << " >" << DirFileJoin(RunDir(), logname) << " 2>&1";
    return Run(cmd);
}

// Stop a previously started instance: ending session fleet ends samp_geo, then the supervisor
// goes and takes the cluster with it.
static void Stop() {
    tempstr rundir = RunDir();
    tempstr x2sup_pidfile = DirFileJoin(rundir, tempstr() << GetProcName() << ".pid");
    i32 x2sup_pid = ParseI32(Trimmed(algo::FileToString(x2sup_pidfile, algo::FileFlags())), 0);
    if (samp_fleet::_db.fg_x2sup.proc.pid > 0 || x2sup_pid > 0) {
        RunScript("session fleet -del\n", "stop.log");
    }
    if (samp_fleet::_db.fg_x2sup.proc.pid > 0) {
        kill(samp_fleet::_db.fg_x2sup.proc.pid, SIGTERM);
        algo_lib::ProcWait(samp_fleet::_db.fg_x2sup.proc);
    }
    if (x2sup_pid > 0) {
        kill(x2sup_pid, SIGTERM);
        for (int i = 0; i < 50 && kill(x2sup_pid, 0) == 0; i++) {
            algo::SleepMsec(100);
        }
        DeleteFile(x2sup_pidfile);
    }
}

// Return VALUE printed to PREC decimals, for a JSON number.
static tempstr FmtNumber(double value, int prec) {
    tempstr ret;
    algo::double_PrintPrec(value, ret, prec, true, false);
    return ret;
}

// Return the meters per degree of longitude at the city's center.  The
// simulator converts with the center's scale everywhere, so a street stays on
// one longitude or latitude.
static double GetMPerLon() {
    return 111320.0 * cos(fleet_lat * M_PI / 180.0);
}

// Create landmark NAME at the crossing EAST blocks east and NORTH blocks north
// of the city's center, with a geofence of RADIUS_M meters around it.  -start
// gives samp_geo one -zone per landmark, and -sim sends each vehicle from one
// landmark to another, so every trip leaves one geofence and enters the next.
static void CreateLandmark(strptr name, int east, int north, u32 radius_m) {
    samp_fleet::FLandmark &landmark = samp_fleet::landmark_Alloc();
    landmark.landmark = name;
    landmark.lat = fleet_lat + double(north) * fleet_block_m / 111320.0;
    landmark.lon = fleet_lon + double(east) * fleet_block_m / GetMPerLon();
    landmark.radius_m = radius_m;
    vrfy_(samp_fleet::landmark_XrefMaybe(landmark));
}

// Create the depot at the center and the six delivery areas around it.  The
// depot comes first, which is how PickDest tells it from an area.  A vehicle
// stops at most one block each way from a landmark's crossing, 283 meters
// off, so a 300-meter geofence holds every stop.  Two centers lie at least
// 632 meters apart, so every position falls in at most one geofence.
static void CreateLandmarks() {
    CreateLandmark("depot", 0, 0, 300);
    CreateLandmark("tribeca", -1, 3, 300);
    CreateLandmark("soho", 1, 6, 300);
    CreateLandmark("chinatown", 4, 2, 300);
    CreateLandmark("seaport", 1, -3, 300);
    CreateLandmark("financial", -3, -3, 300);
    CreateLandmark("battery", -5, -6, 300);
}

// The script that creates the fleet's streams, its session and its reader.
//
//   /public/fleet/pos   - positions, one JSON object per record; MQTT topic
//                         public/fleet/pos names it directly
//   /topic/public.fleet.pos - a link to it, which is what makes it Kafka topic
//                         public.fleet.pos
//   /public/fleet/snap  - samp_geo's snapshot
//   /public/imdb        - samp_geo's output, the keyed change stream; genesis
//                         creates it with a keyed index, as the RESP store, and
//                         links /topic/public.imdb to it, so a Kafka consumer
//                         reads the delivery rows as topic public.imdb
//
// samp_geo writes /public/imdb by position, and a position a Redis SET took would be the
// one the reader's next row lands on, so every principal loses write there.  Root keeps it
// and samp_geo runs as root.  User fleet, the principal a Postgres subscriber logs in as,
// reads.
//
// samp_geo exits when its gateway goes silent for ten seconds, which a busy host can cause,
// and a userproc's restart budget is spent for good.  The checkpoint makes every restart
// exact, so the budget is generous.
static tempstr SetupScript() {
    tempstr exec;
    exec << "samp_geo"
         << " -in:/public/fleet/pos"
         << " -out:/public/imdb"
         << " -cut:/cut/fleet"
         << " -snap:/public/fleet/snap";
    ind_beg(samp_fleet::_db_landmark_curs, landmark, samp_fleet::_db) {
        exec << " -zone:" << landmark.landmark << "," << FmtNumber(landmark.lat, 4) << "," << FmtNumber(landmark.lon, 4) << "," << landmark.radius_m;
    }ind_end;
    tempstr ret;
    ret << "path /public/fleet -create -t:dir\n";
    ret << "path /public/fleet/pos /public/fleet/snap -create\n";
    ret << "path /topic/public.fleet.pos -create -linkto:/public/fleet/pos\n";
    ret << "acl /public/imdb -addperm:all:-w\n";
    ret << "user fleet -create\n";
    ret << "session fleet -create\n";
    ret << "userproc geo -create -t:native-api -session:fleet -maxrestart:1000 -cmd:" << algo::strptr_ToSsim(exec) << "\n";
    return ret;
}

// Return the value of cluster variable NAME, which the cluster wrote to
// data/atfdb/var.ssim in its instance directory (a port it chose, for example), or empty.
static tempstr GetVar(strptr name) {
    tempstr ret;
    ind_beg(algo::FileLine_curs, line, DirFileJoin(RunDir(), "data/atfdb/var.ssim")) {
        atfdb::Var var;
        if (atfdb::Var_ReadStrptrMaybe(var, line) && var.var == name) {
            ret = var.value;
        }
    }ind_end;
    return ret;
}

// Print how to reach the fleet on each protocol with this cluster's ports: the command that
// publishes the simulated vehicles and one command per reader; the second Kafka command
// reads samp_geo's delivery rows.  The map is www/fleet.html
// opened from the checkout, reading over NATS on the WebSocket its ?ws= names.
static void PrintTry() {
    tempstr pub;
    pub << "samp_fleet -sim | mosquitto_pub -l -h 127.0.0.1 -p " << GetVar("mqttport") << " -t public/fleet/pos";
    tempstr kafka;
    kafka << "kcat -b 127.0.0.1:" << GetVar("kafkaport") << " -C -t public.fleet.pos";
    tempstr report;
    report << "kcat -b 127.0.0.1:" << GetVar("kafkaport") << " -C -t public.imdb -o beginning -e -q | grep '^public.delivery '";
    tempstr mqtt;
    mqtt << "mosquitto_sub -h 127.0.0.1 -p " << GetVar("mqttport") << " -t public/fleet/pos";
    tempstr redis;
    redis << "redis-cli -p " << GetVar("respport") << " GET public.vehicle:1";
    tempstr passwd;
    passwd << "x2cli -r -gw::" << GetVar("x2port") << "  # then: passwd fleet";
    tempstr pg;
    pg << "psql -c \"create subscription fleet connection 'host=127.0.0.1 port=" << GetVar("pgport")
       << " sslmode=disable user=fleet password=<pw> dbname=/public/imdb' publication x2cdc"
       << " with (create_slot = false, slot_name = fleet, copy_data = false)\"";
    tempstr url;
    url << "www/fleet.html?ws=127.0.0.1:" << GetVar("httpport");
    tempstr map;
    map << "xdg-open " << strptr_ToBash(url);
    prlog("samp_fleet.try" << Keyval("proto", "mqtt") << Keyval("cmd", pub));
    prlog("samp_fleet.try" << Keyval("proto", "nats") << Keyval("cmd", map));
    prlog("samp_fleet.try" << Keyval("proto", "mqtt") << Keyval("cmd", mqtt));
    prlog("samp_fleet.try" << Keyval("proto", "kafka") << Keyval("cmd", kafka));
    prlog("samp_fleet.try" << Keyval("proto", "kafka") << Keyval("cmd", report));
    prlog("samp_fleet.try" << Keyval("proto", "resp") << Keyval("cmd", redis));
    prlog("samp_fleet.try" << Keyval("proto", "pg") << Keyval("cmd", passwd));
    prlog("samp_fleet.try" << Keyval("proto", "pg") << Keyval("cmd", pg));
}

// Bring up a cluster, create the fleet in it, and print how to reach it.
static void Start() {
    Stop();
    tempstr rundir = RunDir();
    RemDirRecurse(rundir, true);
    CreateDirRecurse(rundir);
    command::x2sup x2sup;
    x2sup.temp = true;
    x2sup.daemon = !samp_fleet::_db.cmdline.fg;
    x2sup.proc = GetProcName();
    x2sup.initdir = rundir;
    bool ok = false;
    if (samp_fleet::_db.cmdline.fg) {
        // x2sup is a direct child, and command::x2sup_Start sets PR_SET_PDEATHSIG in it, so it dies
        // with this process even on SIGKILL.
        samp_fleet::_db.fg_x2sup.cmd = x2sup;
        tempstr logfile = DirFileJoin(rundir, tempstr() << GetProcName() << ".log");
        samp_fleet::_db.fg_x2sup.proc.fstdin << "</dev/null";
        samp_fleet::_db.fg_x2sup.proc.fstdout << ">" << logfile;
        samp_fleet::_db.fg_x2sup.proc.fstderr << ">&1";
        int rc = command::x2sup_Start(samp_fleet::_db.fg_x2sup);
        ok = rc == 0 && samp_fleet::_db.fg_x2sup.proc.pid > 0;
    } else {
        ok = Run(command::x2sup_ToCmdline(x2sup));
    }
    vrfy(ok, "samp_fleet: failed to start the cluster");
    vrfy(WaitReady(), "samp_fleet: the cluster did not become ready");
    ok = RunScript(SetupScript(), "setup.log");
    if (ok) {
        PrintTry();
    } else {
        algo_lib::_db.exit_code = 1;
    }
}

// Return the next number of the simulator's random sequence, uniform in [0,1).  It is an
// xorshift over FDb.rng, so every run gives the same sequence.
static double GetRandom() {
    u64 &x = samp_fleet::_db.rng;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return double(x >> 11) / double(u64(1) << 53);
}

// Return the event time of the position the simulator prints next, in ms since
// epoch: -t0_ms plus the time the positions printed so far stand for.
static i64 GetEventMs() {
    command::samp_fleet &cmd = samp_fleet::_db.cmdline;
    return cmd.t0_ms + i64(double(samp_fleet::_db.nsent) * 1000.0 / cmd.rate);
}

// Send VEHICLE, which stands at the crossing EAST, NORTH, on its next trip.  A
// vehicle that drove to the depot, or has driven nowhere yet, goes to a
// delivery area picked at random, and one that drove to an area returns to the
// depot.  It drives to a crossing next to the landmark's center, picked at
// random, so the vehicles stop at different corners inside the geofence.
//
// A trip to an area gets a key, v<id>-<departure ms>, and a due time.  The
// departure is an event time, so two runs that start at different times write
// different keys.  The due time is the departure plus the street distance at
// 30 m/s, the speed the courier plans with, times a factor between 0.75 and
// 1.25, so a slow vehicle on a tight plan delivers late.  The trip back to the depot has neither.
static void PickDest(samp_fleet::FVehicle &vehicle, double east, double north) {
    samp_fleet::FLandmark &depot = samp_fleet::landmark_qFind(0);
    bool to_area = vehicle.p_landmark == NULL || vehicle.p_landmark == &depot;
    i64 area = 1 + i64(GetRandom() * double(samp_fleet::landmark_N() - 1));
    samp_fleet::FLandmark &landmark = to_area ? samp_fleet::landmark_qFind(area) : depot;
    double center_east = (landmark.lon - fleet_lon) * GetMPerLon();
    double center_north = (landmark.lat - fleet_lat) * 111320.0;
    double factor = 0.75 + GetRandom() * 0.5;
    vehicle.p_landmark = &landmark;
    vehicle.dest_east = (round(center_east / fleet_block_m) + double(int(GetRandom() * 3) - 1)) * fleet_block_m;
    vehicle.dest_north = (round(center_north / fleet_block_m) + double(int(GetRandom() * 3) - 1)) * fleet_block_m;
    double dist = fabs(vehicle.dest_east - east) + fabs(vehicle.dest_north - north);
    i64 now_ms = GetEventMs();
    ch_RemoveAll(vehicle.trip);
    vehicle.due_ms = 0;
    if (to_area) {
        vehicle.trip << "v" << vehicle.id << "-" << now_ms;
        vehicle.due_ms = now_ms + i64(dist / 30.0 * factor * 1000.0);
    }
}

// True when VEHICLE, at the crossing EAST, NORTH, stands at its destination.
static bool AtDest(samp_fleet::FVehicle &vehicle, double east, double north) {
    return fabs(vehicle.dest_east - east) < 1 && fabs(vehicle.dest_north - north) < 1;
}

// Return the heading VEHICLE takes from the crossing EAST, NORTH toward its
// destination crossing, and pick the next destination when it has arrived.
// A vehicle that may go either of two ways keeps its heading three times in
// four, so it turns rarely, and takes either way otherwise.
static double RouteVehicle(samp_fleet::FVehicle &vehicle, double east, double north) {
    if (AtDest(vehicle, east, north)) {
        PickDest(vehicle, east, north);
    }
    double dx = vehicle.dest_east - east;
    double dy = vehicle.dest_north - north;
    double along_x = dx > 0 ? M_PI / 2 : 3 * M_PI / 2;
    double along_y = dy > 0 ? 0 : M_PI;
    double ret = fabs(dx) < 1 ? along_y : along_x;
    if (fabs(dx) >= 1 && fabs(dy) >= 1) {
        bool keep_x = fabs(sin(vehicle.heading) - sin(along_x)) < 0.01;
        bool keep_y = fabs(cos(vehicle.heading) - cos(along_y)) < 0.01;
        double draw_keep = GetRandom();
        double draw_way = GetRandom();
        bool keep = (keep_x || keep_y) && draw_keep < 0.75;
        ret = keep ? (keep_x ? along_x : along_y) : (draw_way < 0.5 ? along_x : along_y);
    }
    return ret;
}

// Return the coordinate of the next crossing past S meters on a street, going
// up the axis when DIR is positive and down it when negative.  A vehicle that
// stands on a crossing goes on to the next one.
static double GetNextCrossM(double s, double dir) {
    double k = s / fleet_block_m;
    return dir > 0 ? (floor(k + 1e-6) + 1) * fleet_block_m : (ceil(k - 1e-6) - 1) * fleet_block_m;
}

// Place -nvehicle vehicles on the streets: each starts somewhere along a block
// next to a random crossing, already on a trip to a delivery area, and drives
// at a speed between 25 and 35 m/s.  The speed is a highway's, so a trip
// across the city takes a minute or two of the demo.
static void CreateVehicles() {
    int ncross = int(fleet_edge_m / fleet_block_m) - 1;
    for (u32 i = 0; i < samp_fleet::_db.cmdline.nvehicle; i++) {
        samp_fleet::FVehicle &vehicle = samp_fleet::vehicle_Alloc();
        double east = double(int(GetRandom() * (2 * ncross + 1)) - ncross) * fleet_block_m;
        double north = double(int(GetRandom() * (2 * ncross + 1)) - ncross) * fleet_block_m;
        vehicle.id = i + 1;
        PickDest(vehicle, east, north);
        vehicle.heading = RouteVehicle(vehicle, east, north);
        double along = GetRandom() * fleet_block_m * 0.5;
        east += double(lround(sin(vehicle.heading))) * along;
        north += double(lround(cos(vehicle.heading))) * along;
        vehicle.lat = fleet_lat + north / 111320.0;
        vehicle.lon = fleet_lon + east / GetMPerLon();
        vehicle.speed = 25 + GetRandom() * 10;
        vrfy_(samp_fleet::vehicle_XrefMaybe(vehicle));
    }
}

// Move VEHICLE for DT seconds along its street, and at each crossing it reaches take the
// heading RouteVehicle returns.  A vehicle that reaches its destination stops there for
// the rest of the step, and leaves on its next trip at the next step.  So the position
// printed at arrival lies at the stop, which every geofence holds, and still carries the
// trip, whatever the rate: each trip to an area prints one position inside the area.
static void MoveVehicle(samp_fleet::FVehicle &vehicle, double dt) {
    double north = (vehicle.lat - fleet_lat) * 111320.0;
    double east = (vehicle.lon - fleet_lon) * GetMPerLon();
    double dist = vehicle.speed * dt;
    if (AtDest(vehicle, east, north)) {
        vehicle.heading = RouteVehicle(vehicle, east, north);
    }
    bool arrived = false;
    while (dist > 1e-9 && !arrived) {
        double dx = double(lround(sin(vehicle.heading)));
        double dy = double(lround(cos(vehicle.heading)));
        double along = dx != 0 ? east : north;
        double gap = fabs(GetNextCrossM(along, dx != 0 ? dx : dy) - along);
        double step = dist < gap ? dist : gap;
        east += dx * step;
        north += dy * step;
        dist -= step;
        if (step == gap) {
            east = round(east / fleet_block_m) * fleet_block_m;
            north = round(north / fleet_block_m) * fleet_block_m;
            arrived = AtDest(vehicle, east, north);
            if (!arrived) {
                vehicle.heading = RouteVehicle(vehicle, east, north);
            }
        }
    }
    vehicle.lat = fleet_lat + north / 111320.0;
    vehicle.lon = fleet_lon + east / GetMPerLon();
}

// Timehook: print the next position and schedule the one after it.
//
// Positions go round the vehicles in turn, one per 1/-rate seconds, so each vehicle moves
// every -nvehicle positions and covers the time that took.  The event time is -t0_ms plus
// the time the position stands for, never the clock at printing, so a run is a function of
// its options.  After -nmsg positions the hook stops rescheduling and the main loop ends.
static void SimStep() {
    command::samp_fleet &cmd = samp_fleet::_db.cmdline;
    u32 nvehicle = u32(samp_fleet::vehicle_N());
    samp_fleet::FVehicle &vehicle = samp_fleet::vehicle_qFind(samp_fleet::_db.nsent % nvehicle);
    MoveVehicle(vehicle, double(nvehicle) / cmd.rate);
    lib_json::FNode &root = lib_json::NewObjectNode(NULL);
    lib_json::NewNumberNode(&root, "id", tempstr() << vehicle.id);
    lib_json::NewNumberNode(&root, "t", tempstr() << GetEventMs());
    lib_json::NewNumberNode(&root, "lat", FmtNumber(vehicle.lat, 6));
    lib_json::NewNumberNode(&root, "lon", FmtNumber(vehicle.lon, 6));
    lib_json::NewNumberNode(&root, "spd", FmtNumber(vehicle.speed, 1));
    lib_json::NewStringNode(&root, "to", vehicle.p_landmark->landmark);
    if (ch_N(vehicle.trip) > 0) {
        lib_json::NewStringNode(&root, "trip", vehicle.trip);
        lib_json::NewNumberNode(&root, "due", tempstr() << vehicle.due_ms);
    }
    prlog(lib_json::JsonSerializeDelete(root));
    samp_fleet::_db.nsent++;
    if (cmd.nmsg == 0 || samp_fleet::_db.nsent < cmd.nmsg) {
        algo_lib::ThScheduleIn(samp_fleet::_db.th_sim, algo::ToSchedTime(1.0 / cmd.rate));
    }
}

// Start the simulator: create the vehicles, fix the first position's event time, and
// schedule it.
static void StartSim() {
    command::samp_fleet &cmd = samp_fleet::_db.cmdline;
    vrfy(cmd.nvehicle > 0 && cmd.rate > 0, "samp_fleet: -sim needs -nvehicle and -rate above zero");
    if (cmd.t0_ms == 0) {
        cmd.t0_ms = algo::CurrUnTime().value / algo::UNTIME_PER_MSEC;
    }
    CreateVehicles();
    algo_lib::hook_Set0(samp_fleet::_db.th_sim, SimStep);
    algo_lib::ThScheduleIn(samp_fleet::_db.th_sim, algo::ToSchedTime(0));
}

// Entry point: stop, start and simulate in that order, as the options ask.  A -start with
// -fg stays up until stdin ends and stops the fleet on the way out; a start whose setup
// failed says nothing is ready and stops at once.  Every client this process runs is pointed
// at the fleet's instance through X2INITDIR, whatever the caller's shell exported.
void samp_fleet::Main() {
    if (_db.cmdline.stop || _db.cmdline.start) {
        setenv(algo_lib::dev_envvar_X2INITDIR, Zeroterm(RunDir()), 1);
    }
    CreateLandmarks();
    if (_db.cmdline.stop) {
        Stop();
    }
    if (_db.cmdline.start) {
        Start();
    }
    if (_db.cmdline.sim) {
        StartSim();
        samp_fleet::MainLoop();
    }
    if (_db.cmdline.fg && _db.cmdline.start) {
        if (algo_lib::_db.exit_code == 0) {
            // Tell the wrapper we are up, then block on stdin until Ctrl-D, atf_comp closing the pipe, or
            // a signal.
            prlog("FLEET_READY");
            char buf[256];
            while (read(0, buf, sizeof(buf)) > 0) {
            }
        }
        Stop();
    }
}
