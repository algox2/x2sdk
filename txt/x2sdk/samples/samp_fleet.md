## samp_fleet: one stream, five protocols
<a href="#samp_fleet-one-stream-five-protocols"></a>
A local courier runs a dozen vans.  Each van reports its position over MQTT,
and four readers use the positions:

- The customer's tracking page draws the van on a map.
- Support asks "where is van 3 right now?", a lookup by key over Redis.
- Postgres keeps the delivery records, one row per delivery.  The shop pays per
  delivery and is charged from these records, so one delivery is one row.
- A Kafka consumer writes the reports, such as the on-time rate.

The usual stack puts an MQTT broker, a Kafka connector, a cache job and a
database sink between them.  Each of those keeps its own offsets and restarts in
its own way.

The sample has zones, so a delivery record says a van entered its delivery
area.  It writes the records, and charging the shop is the work of whatever
reads them.

In samp_fleet, one X2 cluster is the broker, the log, the cache and the
replication source.  Every client reads or writes a stream with its own stock
client library.  The only program in the middle is one reader, samp_geo, which
works out which geofence each vehicle stands in and writes each delivery's row.  The options are in the tool
references of [samp_fleet](/txt/exe/samp_fleet/README.md) and
[samp_geo](/txt/exe/samp_geo/README.md).

### Running it
<a href="#running-it"></a>
`-start` brings up its own cluster and prints one command per protocol, with the
ports that the cluster chose, as `samp_fleet.try` lines.  Its reader is a
userproc, which in the Docker image needs a seccomp profile that allows it
([README](/txt/x2sdk/guides/local.md#userprocs-in-docker)).

```bash
samp_fleet -start
samp_fleet -sim | mosquitto_pub -l -h 127.0.0.1 -p <mqttport> -t public/fleet/pos
kcat -b 127.0.0.1:<kafkaport> -C -t public.fleet.pos
kcat -b 127.0.0.1:<kafkaport> -C -t public.imdb -o beginning -e -q | grep '^public.delivery '
redis-cli -p <respport> GET public.vehicle:1
samp_fleet -stop
```

The second `kcat` prints the delivery records, each with the time the van
entered its area, `time_ms`, and the time it was due, `due_ms`.  A van takes
about a minute to reach an area, so let the simulator run that long first.

Open `www/fleet.html?ws=127.0.0.1:<httpport>` in a browser to see the fleet on a
map.  The page reads over NATS on the gateway's WebSocket.

The last two `try` lines subscribe a Postgres database to the output
([samp_cdc](/txt/x2sdk/samples/samp_cdc.md#running-it) shows one way to run
Postgres).  First give user `fleet` a password: run the printed `x2cli` at a
terminal with `X2INITDIR=run/public/fleet.dev1`, the cluster's directory, since
without it `-r` does not log in as root.  Type `passwd fleet` there, and put the
password in place of `<pw>` in the `psql` line.  The subscribing database needs
the four tables before the `create subscription`:

```bash
psql -c 'create table vehicle(id int primary key, lat float8, lon float8, zone text, time_ms int8)'
psql -c 'create table alert(id int8 primary key, vehicle int, zone text, kind text, time_ms int8)'
psql -c 'create table zone(zone text primary key, lat float8, lon float8, radius_m float8)'
psql -c 'create table delivery(trip text primary key, vehicle int, zone text, time_ms int8, due_ms int8)'
```

### -start is a cluster and a script
<a href="#-start-is-a-cluster-and-a-script"></a>
`Start` launches `x2sup -temp` and waits for the `READY_FOR_TEST` line in its
log.  Everything after that is one script of `x2cli` verbs, run as root:

```c++
inline-command: src_ed -where:name:samp_fleet.SetupScript -text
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
```

Each line of the script stands for one feature, which a section below describes.
Your own application can start the same way, as a list of verbs that one `x2cli`
runs.

### Vehicles publish over MQTT, straight into a stream
<a href="#vehicles-publish-over-mqtt-straight-into-a-stream"></a>
The MQTT topic `public/fleet/pos` names the stream `/public/fleet/pos`.  The
gateway stores each publish as one record, an `x2.RawMsg` that carries the JSON
the vehicle sent.  No broker sits in front of the stream
([protocols.md](/txt/x2/protocols.md#mqtt)).

`-sim` stands in for the vans.  Each drives from the depot to one of six
delivery areas and back.  It prints one JSON line per position, and
`mosquitto_pub -l` publishes each line.  A position on the way to an area names
the trip and the time its delivery is due:
`{"id":3,"t":1010,"lat":40.719986,"lon":-74.01285,"spd":28.6,"to":"tribeca","trip":"v3-1000","due":21026}`.  The simulator's random sequence has a
fixed seed.  The event time of its first position is `-t0_ms`.  So a test that
fixes `-t0_ms` publishes the same positions on every run.

### A link makes the stream a Kafka topic
<a href="#a-link-makes-the-stream-a-kafka-topic"></a>
`path /topic/public.fleet.pos -create -linkto:/public/fleet/pos` creates a link
under `/topic`.  A Kafka client sees every stream under `/topic` as a topic, so
`kcat` reads the positions as topic `public.fleet.pos`
([protocols.md](/txt/x2/protocols.md#kafka)).  The browser subscribes to the
same stream as NATS subject `public.fleet.pos`
([protocols.md](/txt/x2/protocols.md#nats)).  No data is copied for either.
Genesis links `/topic/public.imdb` to samp_geo's output, so the reports read
the delivery records as a topic too.

### samp_geo reads the positions with a checkpoint
<a href="#samp_geo-reads-the-positions-with-a-checkpoint"></a>
samp_geo is a native-api userproc built the same way as
[samp_agg](/txt/x2sdk/samples/samp_agg.md).  Its `Main` names a cut entry, a snapshot
stream, one input and one output, and sets three hooks.  Its state is one row
per vehicle, holding the geofence that the vehicle last stood in and the last
trip it delivered.

Each position becomes one source transaction on the output.  The transaction
holds the vehicle's row, one alert row for each geofence the vehicle left or
entered, a delivery row when the position completes a trip, and a source
position row that ends it.  Every row is an `x2.SsimMsg`,
published through one helper:

```c++
inline-command: src_ed -where:name:samp_geo.EmitRow -text
// Publish one row, DATA with VERB, at the output's next position.
static void EmitRow(x2::SsimVerb verb, algo::strptr data) {
    algo::ByteAry &buf = samp_geo::_db.rowbuf;
    ary_RemoveAll(buf);
    x2::SsimMsg_FmtAlloc(ary_GetAlloc(buf), verb, data);
    lib_x2cli::CkptEmit(samp_geo::_db.c_out, (ams::MsgHeader*)buf.ary_elems);
}
```

### One output is a Postgres source and a Redis store
<a href="#one-output-is-a-postgres-source-and-a-redis-store"></a>
The rows are in the format that `x2cdc` writes, so a Postgres database applies
them with a stock `CREATE SUBSCRIPTION`
([protocols.md](/txt/x2/protocols.md#postgres-logical-replication)).

The cluster also keys each row by its table and primary key, such as
`public.vehicle:3`.  `/public/imdb` carries a keyed index, so a RESP `GET` of
that key answers with the vehicle's latest row
([kvstream.md](/txt/x2/kvstream.md)).  So one stream serves both, under one
checkpoint.

### One delivery is one row
<a href="#one-delivery-is-one-row"></a>
The shop is charged from the delivery records, so a delivery that wrote two
rows would be charged twice.  An alert row is the wrong record to charge from:
a van whose positions jitter across an area's edge enters it twice, and a van
crosses other areas on its way.  So the delivery's key is the trip, which every
position of the trip names.  The first position of a trip inside the area the
trip drives to writes the row, and samp_geo's checkpointed state then holds
that trip as the van's last delivered one, so a later position of the trip
writes none.

```c++
inline-command: src_ed -where:name:samp_geo.EmitDelivery -text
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
```

A replayed input changes none of this, for the reason the next section gives.

### The output position comes from the input position
<a href="#the-output-position-comes-from-the-input-position"></a>
A Postgres subscriber names its place in the stream by position.  The position
row of the transaction for input position P states `lsn:P+1`.  Its commit time
is the position's own event time.  Nothing in samp_geo reads the wall clock.  So
a restart from a checkpoint writes the same transactions at the same positions,
and the subscriber never applies one twice.

### An ACL keeps other writers off the output
<a href="#an-acl-keeps-other-writers-off-the-output"></a>
samp_geo writes `/public/imdb` by position.  A Redis `SET` from some other
client would take the position that samp_geo's next row needs.  `acl
/public/imdb -addperm:all:-w` denies write to every principal but root, and
samp_geo runs as root.  A `SET` answers `NOPERM` ([acl.md](/txt/x2/acl.md)).

`user fleet -create` creates the principal that a Postgres subscriber logs in
as.  It reads, like everyone.

### A named session ends the reader with one verb
<a href="#a-named-session-ends-the-reader-with-one-verb"></a>
`session fleet -create` creates a session that no connection owns.  samp_geo is
created in it with `-session:fleet`.  `samp_fleet -stop` sends `session fleet
-del`, and the supervisor kills every process of that session wherever it runs
([userproc.md](/txt/x2/userproc.md#grouping-services-in-a-named-session)).

`-maxrestart:1000` gives samp_geo a large restart budget.  It leaves when its
gateway is silent for ten seconds, which a busy host can cause.  A restart costs
nothing, because it resumes from the checkpoint.

### The X2 features it uses
<a href="#the-x2-features-it-uses"></a>
| feature                               | in samp_fleet                      | read about it in |
| ------------------------------------- | ---------------------------------- | ---------------- |
| MQTT publish into a stream            | topic `public/fleet/pos`           | [protocols.md](/txt/x2/protocols.md#mqtt) |
| a stream read as a Kafka topic        | `/topic/public.fleet.pos`          | [protocols.md](/txt/x2/protocols.md#kafka) |
| NATS over WebSocket                   | `www/fleet.html`                   | [protocols.md](/txt/x2/protocols.md#nats) |
| native-api userproc with a checkpoint | samp_geo                           | [checkpoint.md](/txt/x2/checkpoint.md) |
| Postgres logical replication          | rows in `x2cdc` format             | [protocols.md](/txt/x2/protocols.md#postgres-logical-replication) |
| keyed index read by RESP `GET`        | `/public/imdb`                     | [kvstream.md](/txt/x2/kvstream.md) |
| ACL on a stream                       | `acl /public/imdb -addperm:all:-w` | [acl.md](/txt/x2/acl.md) |
| named session                         | `session fleet`                    | [userproc.md](/txt/x2/userproc.md#grouping-services-in-a-named-session) |

### Making it yours
<a href="#making-it-yours"></a>
- Read your devices' payload.  The JSON fields are parsed in samp_geo's
  `CkptInputCb`.
- Keep other tables.  `EmitSchema` declares the tables and their columns, and
  the input hook writes their rows.  The type oids are Postgres's own.
- Add a protocol.  Every stream is reachable by every protocol the gateway
  speaks.  A Kafka name for a stream is one more link under `/topic`.
- Test it the way the sample does.  The `samp_fleet.Smoke` comptest starts the
  fleet with `-fg`, publishes a fixed `-sim` run, and reads the result over each
  protocol.
