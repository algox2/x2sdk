## samp_geo - Sample geofence userproc: vehicle positions into a keyed change stream for Postgres and Redis
<a href="#samp_geo"></a>

samp_geo reads vehicle positions from `-in` and writes where each vehicle is to
`-out`, as a change stream in the format `x2cdc` writes.  A position is a JSON object naming a vehicle `id`, its event time `t`
in milliseconds, and a `lat` and `lon`; an MQTT client publishes it as it is.
samp_geo checks each position against the geofences `-zone` names, each a
circle given as `name,lat,lon,radius_m`.  A position may also name the zone the
vehicle drives to, as `to`, the key of that trip, as `trip`, and the time its
delivery is due, as `due` in milliseconds.

Each position becomes one source transaction on the output:

```
x2.SsimMsg  verb:replace  data:"public.vehicle  id:3  lat:40.723981  lon:-74.004187  zone:soho  time_ms:1190"
x2.SsimMsg  verb:insert   data:"public.alert  id:5  vehicle:3  zone:soho  kind:enter  time_ms:1190"
x2.SsimMsg  verb:insert   data:"public.delivery  trip:v3-1000  vehicle:3  zone:soho  time_ms:1190  due_ms:1500"
x2.SsimMsg  verb:replace  data:"x2.CdcSrcpos  srcpos:samp_geo  lsn:3  xid:2  time:..."
```

The vehicle's row comes first, then an alert row for each geofence the vehicle
left or entered, then a delivery row when the position completes a trip, then
the srcpos row that ends the transaction.  A vehicle's
first row is an insert and every later one a replace.  The schema rows of four
tables, `public.vehicle`, `public.alert`, `public.delivery` and `public.zone`, come before the first
vehicle, followed by one `public.zone` row per `-zone`.  A
record that is not a position writes nothing, and one that fails to parse is
reported as `samp_geo.bad_position`.

samp_geo writes one `public.delivery` row per trip, and the row's key is the
trip.  The first position of a trip that falls in the zone the trip drives to
writes the row, with the position's time and the trip's due time.  A later
position of the same trip writes none, so a vehicle that leaves the zone and
returns, or a position sent twice, adds no row.  A delivery comes after the vehicle's
last one, so a rerun of samp_fleet with the same `-t0_ms`, whose trips have rows
already, adds none.  A zone the vehicle crosses on
its way writes alerts and no delivery.  A business that pays per delivery
counts these rows: a delivery is on time when `time_ms` is at most `due_ms`.
The rule holds while each vehicle's positions arrive in trip order.  A trip
names a zone, never an address, so a row says the vehicle entered the delivery
area.

The output is two things at once.  A Postgres database applies it with a stock
`CREATE SUBSCRIPTION`
([protocols.md](/txt/x2/protocols.md#postgres-logical-replication)).  And on a
stream with a keyed index, which is what `/public/imdb` is, every row is also a
key: `redis-cli GET public.vehicle:<id>` answers with the vehicle's row, and
`GET public.alert:<id>` with an alert.  So the default output is
`/public/imdb`, the stream the Redis front end keeps its keys on.

Run it as a native-api userproc with a cut entry.  The output depends only on
the positions and their order: a transaction's source position is the input
position, and its commit time is the position's event time.  A restart resumes
from the last checkpoint and writes the same records at the same positions, and
a Postgres subscriber reading the output never sees a transaction twice.

On a local X2 ([README](/txt/x2sdk/guides/local.md#starting-a-local-x2)), create the
input and the snapshot stream and start the reader, as root in `x2cli`.  The
first run finds no cut entry and starts at the beginning of the input.  In the
Docker image a userproc needs a seccomp profile that allows it
([README](/txt/x2sdk/guides/local.md#userprocs-in-docker)).

```bash
x2cli -r <<EOF
path /public/fleet -create -t:dir
path /public/fleet/pos /public/fleet/snap -create
userproc geo -create -t:native-api -maxrestart:3 -cmd:'samp_geo -in:/public/fleet/pos -cut:/cut/fleet -snap:/public/fleet/snap -zone:depot,40.7128,-74.0060,400'
EOF
samp_fleet -sim -nmsg:20 | mosquitto_pub -l -h 127.0.0.1 -p <mqttport> -t public/fleet/pos
redis-cli -p <respport> GET public.vehicle:1
```

`x2cfg -gw:mqtt-0` and `x2cfg -gw:resp-0` print the two ports.

samp_geo writes its output by position, so no other writer may share it.

samp_geo is the reader of [samp_fleet](/txt/x2sdk/samples/samp_fleet.md), whose SDK
walk-through follows its source.

### Syntax
<a href="#syntax"></a>
```usage
samp_geo: Sample geofence userproc: vehicle positions into a keyed change stream for Postgres and Redis
Usage: samp_geo [options]
    OPTION       TYPE    DFLT            COMMENT
    -in          string  ""              Input stream of vehicle positions, one JSON object per record
    -proc        string  ""              How this process attaches: <proc_id>, or a key:value list
    -out         string  "/public/imdb"  Output: a keyed change stream; /public/imdb is the store RESP GET reads
    -cut         string  ""              Cut entry this reader stands on; its cut is what a restart resumes from
    -snap        string  ""              Stream this reader writes its snapshot to
    -zone...     string                  Geofence name,lat,lon,radius_m; repeat for more zones
    -ckpt_every  int     100             Take a checkpoint every N records read; 0 = never
    -verbose     flag                    Verbosity level (0..255); alias -v; cumulative
    -debug       flag                    Debug level (0..255); alias -d; cumulative
    -trace       string  ""              Trace expression: log categories to enable, as category[:filter],...
    -help                                Print help and exit; alias -h
    -version                             Print version and exit
    -signature                           Show signatures and exit; alias -sig
```

### Options
<a href="#options"></a>
#### -in -- Input stream of vehicle positions, one JSON object per record
<a href="#-in"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

The value is a comma-separated list of key:value tokens, in which a bare token
is the proc id.  The keys are `id`, `prefix`, `in`, `out`, `nick`, `gw` and
`shadow`.  x2sup sets the option when it runs samp_geo as a native-api
userproc.

#### -out -- Output: a keyed change stream; /public/imdb is the store RESP GET reads
<a href="#-out"></a>

#### -cut -- Cut entry this reader stands on; its cut is what a restart resumes from
<a href="#-cut"></a>

#### -snap -- Stream this reader writes its snapshot to
<a href="#-snap"></a>

#### -zone -- Geofence name,lat,lon,radius_m; repeat for more zones
<a href="#-zone"></a>

#### -ckpt_every -- Take a checkpoint every N records read; 0 = never
<a href="#-ckpt_every"></a>
