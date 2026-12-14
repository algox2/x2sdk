## samp_fleet - Sample fleet telemetry: MQTT in; Kafka, Redis, Postgres and NATS out of one stream
<a href="#samp_fleet"></a>

samp_fleet runs the vehicle-tracking backend of a local courier on a local
cluster: a dozen vans that drive from a depot to delivery areas and back.  `-start` brings
up the cluster, creates the fleet's streams, and starts
[samp_geo](/txt/exe/samp_geo/README.md) as a userproc.  `-sim` prints
simulated vehicle positions for an MQTT client to publish, and `-stop` takes
the fleet and its cluster down.

```bash
samp_fleet -start                     # bring the fleet up; prints a command per protocol
samp_fleet -sim | mosquitto_pub -l -h 127.0.0.1 -p <mqttport> -t public/fleet/pos
kcat -b 127.0.0.1:<kafkaport> -C -t public.fleet.pos
kcat -b 127.0.0.1:<kafkaport> -C -t public.imdb -o beginning -e -q | grep '^public.delivery '
redis-cli -p <respport> GET public.vehicle:1
samp_fleet -stop                      # take it down
```

`-start` prints each of these with the ports the cluster chose, as
`samp_fleet.try` lines.

[The SDK walk-through](/txt/x2sdk/samples/samp_fleet.md) follows the source and names
the X2 feature each part uses.

### Syntax
<a href="#syntax"></a>
```usage
samp_fleet: Sample fleet telemetry: MQTT in; Kafka, Redis, Postgres and NATS out of one stream
Usage: samp_fleet [options]
    OPTION      TYPE    DFLT    COMMENT
    -initdir    string  ""      Instance directory of -start and -stop; empty means run/public/fleet.<env>
    -env        string  "dev1"  Target environment
    -stop                       Stop the fleet and the cluster it runs in
    -start                      Start a cluster, create the fleet's streams, and launch its userprocs
    -sim                        Print simulated vehicle positions to stdout, one JSON object per line
    -nvehicle   int     12      (with -sim) Number of vehicles
    -rate       double  10      (with -sim) Positions per second, all vehicles together
    -nmsg       int     0       (with -sim) Positions to print before exiting; 0 = forever
    -t0_ms      int     0       (with -sim) Event time of the first position, ms since epoch; 0 = now
    -fg                         (with -start) Run x2sup as a child; print FLEET_READY and stay until stdin ends
    -verbose    flag            Verbosity level (0..255); alias -v; cumulative
    -debug      flag            Debug level (0..255); alias -d; cumulative
    -trace      string  ""      Trace expression: log categories to enable, as category[:filter],...
    -help                       Print help and exit; alias -h
    -version                    Print version and exit
    -signature                  Show signatures and exit; alias -sig
```

### The streams
<a href="#the-streams"></a>

| stream                             | written by                                   | read by |
| ---------------------------------- | -------------------------------------------- | ------- |
| `/public/fleet/pos`                | vehicles, over MQTT topic `public/fleet/pos` | samp_geo; Kafka as topic `public.fleet.pos`; MQTT and NATS subscribers |
| `/public/imdb`                     | samp_geo                                     | a Postgres subscriber; `redis-cli GET public.vehicle:<id>`; Kafka as topic `public.imdb` |
| `/public/fleet/snap`, `/cut/fleet` | samp_geo's checkpoint                        | samp_geo, when it restarts |

A position is one JSON object:
`{"id":1,"t":1000,"lat":40.709991,"lon":-73.994149,"spd":30.6,"to":"chinatown","trip":"v1-1000","due":34778}`,
where `t` is its event time in milliseconds and `to` is the landmark the
vehicle drives to.  On the way to a delivery area, `trip` is the key of the
trip and `due` the event time by which its delivery is due.  A position on the
way back to the depot has neither.  `/topic/public.fleet.pos` is a
link to the stream, so a Kafka client reads it as topic `public.fleet.pos`,
and genesis links `/topic/public.imdb` to samp_geo's output.
`/public/imdb` is the stream the Redis front end keeps its keys on, so samp_geo's
rows are what `GET` finds there.  `-start` denies write on it to every principal
but root, so a `SET` answers `NOPERM`.

The output carries four tables.  `public.vehicle` holds one row per vehicle,
with its last position and the geofence it stands in.  `public.alert` holds one
row per geofence a vehicle entered or left.  `public.delivery` holds one row
per trip whose vehicle reached its delivery area, keyed by the trip, with the
time it entered and the time it was due.  `public.zone` holds one row per
geofence, with its center and radius.  The geofences are `depot` and the
delivery areas `tribeca`, `soho`, `chinatown`, `seaport`, `financial` and
`battery`, each a circle of 300 meters in lower Manhattan, where the simulator
drives.

### The four readers
<a href="#the-four-readers"></a>

| reader           | a delivery business uses it as                | reads |
| ---------------- | --------------------------------------------- | ----- |
| the map          | the customer's tracking page                  | positions, and samp_geo's rows |
| a Redis `GET`    | support's lookup: where is van 3 right now?   | `public.vehicle:3` |
| a Postgres table | the delivery records the shop is charged from | `public.delivery`, one row per delivery |
| a Kafka consumer | reports, such as the on-time rate             | topic `public.imdb` |

The shop pays per delivery, so one delivery is one row:
[samp_geo](/txt/exe/samp_geo/README.md) keys the row by the trip and writes it
once.  A delivery is on time when its `time_ms` is at most its `due_ms`.  The
sample has zones, so a row says a van entered its delivery area.  It writes
the records, and charging the shop is the work of whatever reads them.

### Subscribing Postgres
<a href="#subscribing-postgres"></a>

A subscriber logs in as user `fleet`, which `-start` creates with no password.
Give it one, create the four tables, and subscribe:

```bash
x2cli -r -gw::<x2port>        # then: passwd fleet
psql -c 'create table vehicle(id int primary key, lat float8, lon float8, zone text, time_ms int8)'
psql -c 'create table alert(id int8 primary key, vehicle int, zone text, kind text, time_ms int8)'
psql -c 'create table zone(zone text primary key, lat float8, lon float8, radius_m float8)'
psql -c 'create table delivery(trip text primary key, vehicle int, zone text, time_ms int8, due_ms int8)'
psql -c "create subscription fleet connection 'host=127.0.0.1 port=<pgport> sslmode=disable user=fleet password=<pw> dbname=/public/imdb' publication x2cdc with (create_slot = false, slot_name = fleet, copy_data = false)"
```

The subscriber applies every position published so far and then keeps up.  It
resumes where it stopped after a restart or an `alter subscription ... disable`.

### The map
<a href="#the-map"></a>

`www/fleet.html` draws the fleet in a browser, and it reads over NATS on the
gateway's WebSocket.  Open it from the checkout with the gateway's HTTP port in
`?ws=`, which `-start` prints: `www/fleet.html?ws=127.0.0.1:<httpport>`.  It
subscribes to `public.fleet.pos` for the positions, and to `public.imdb` for
samp_geo's rows, which color a vehicle standing in a geofence and list the
alerts.  The geofences it draws are the ones `-start` gives samp_geo.

### The simulator
<a href="#the-simulator"></a>

`-sim` prints positions for `-nvehicle` vehicles, one line at a time, paced at
`-rate` lines per second.  The vehicles take turns, so each moves once per
`-nvehicle` lines.  The vehicles drive on a grid of streets, one every 200
meters east-west and north-south, out to 1.6 kilometers from the center of the
city.  Each vehicle drives from the depot to a delivery area picked at random
and back, between the landmarks whose geofences `-start` gives samp_geo.  Each
position names the landmark the vehicle drives to, as `"to"`.  A trip to an
area gets the key `v<id>-<departure ms>` and a due time: the departure plus the
street distance at 30 m/s, times a random factor between 0.75 and 1.25.  A
vehicle drives at its own speed between 25 and 35 m/s, so a slow one on a
tight plan is late.  A vehicle stops at a crossing inside the landmark's
geofence until its next line, so the line it prints on arrival lies inside the
area and carries the trip, at any rate.  The samp_fleet page draws
the same streets.  The run is a function of its options: the random sequence
has a fixed seed, and the event time of the first line is `-t0_ms`, or the
current time when it is zero.  `-nmsg` stops the run after that
many lines.

### Options
<a href="#options"></a>
#### -initdir -- Instance directory of -start and -stop; empty means run/public/fleet.<env>
<a href="#-initdir"></a>

#### -env -- Target environment
<a href="#-env"></a>

#### -stop -- Stop the fleet and the cluster it runs in
<a href="#-stop"></a>

#### -start -- Start a cluster, create the fleet's streams, and launch its userprocs
<a href="#-start"></a>

#### -sim -- Print simulated vehicle positions to stdout, one JSON object per line
<a href="#-sim"></a>

#### -nvehicle -- (with -sim) Number of vehicles
<a href="#-nvehicle"></a>

#### -rate -- (with -sim) Positions per second, all vehicles together
<a href="#-rate"></a>

#### -nmsg -- (with -sim) Positions to print before exiting; 0 = forever
<a href="#-nmsg"></a>

#### -t0_ms -- (with -sim) Event time of the first position, ms since epoch; 0 = now
<a href="#-t0_ms"></a>

#### -fg -- (with -start) Run x2sup as a child; print FLEET_READY and stay until stdin ends
<a href="#-fg"></a>
