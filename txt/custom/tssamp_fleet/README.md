## tssamp_fleet - The samp_fleet page: vehicles on a map, with the geofences samp_geo checks them against


### Description
<a href="#description"></a>
The page is the dispatch page of the local courier that
[samp_fleet](/txt/exe/samp_fleet/README.md) simulates.  The map draws the
city's streets, the ones the simulator drives on, and each vehicle is a black
van that moves smoothly between its positions.  Each geofence, the depot or a
delivery area, has a callout that counts the vans inside it, and it flashes
when a van enters or leaves.

Two panels lie over the map.  The one on the left holds the picked van's
tracking card, the lookup of a van by its number, the delivery records, the
areas' activity and every van.  The one on the right holds the counts of the
fleet and a bar per delivery area.  Each part shows what one reader of a
delivery business receives:

| part             | shows                                        | reader |
| ---------------- | -------------------------------------------- | ------ |
| tracking card    | the picked van, its trip and its due time    | the map |
| Where is van     | the van's `public.vehicle` row, by its key   | a Redis `GET` |
| Delivery records | the newest `public.delivery` rows            | a Postgres table |
| right panel      | the on-time rate, and the deliveries by area | a Kafka consumer |

The Customer view button under the tracking card shows the tracking page as
the van's customer sees it: that van alone, followed on the map.  The page
itself reads every record over the gateway's WebSocket.

The page reads two streams over the gateway that serves it.  The positions come
from `/public/fleet/pos`, whichever language's simulator or MQTT client wrote
them.  The zones, each vehicle's zone, the alerts and the deliveries come from `/public/imdb`,
where [samp_geo](/txt/exe/samp_geo/README.md) writes its table.  So the page
draws the geofences samp_geo was started with, and it holds no code of either
program.

x2ui serves the build at `/demo/fleet/`, and the Courier fleet app shows it
in its Map tile.  [Courier fleet](/txt/x2ui/geo.md) says what to watch.

### Running it
<a href="#running-it"></a>
The sources are in ts/samp_fleet.  `abt_ts -build` installs the package and
builds `dist/`.  abt builds nothing here, and the namespace carries the
sources' license.

To run the page on its own, start a fleet and serve the page against it:

```bash
samp_fleet -start -initdir:temp/fleet
FLEET_GW=127.0.0.1:<httpport> pnpm -C ts/samp_fleet dev
```

`-start` prints the gateway's HTTP port in its `nats` line.  Open
`http://127.0.0.1:5189/`, then drive the vehicles:

```bash
samp_fleet -sim -rate:20 | x2write -r /public/fleet/pos
```

`pnpm -C ts/samp_fleet check --mqtt 127.0.0.1:<mqttport>` drives the vehicles
past the page in a headless Chrome and checks that it draws the zones, the
vehicles, a delivery and the alerts.  `samp_fleet -stop -initdir:temp/fleet` ends the fleet.
