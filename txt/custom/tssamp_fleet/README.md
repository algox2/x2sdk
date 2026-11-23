## tssamp_fleet - The samp_fleet page: vehicles on a map, with the geofences samp_geo checks them against


### Description
<a href="#description"></a>
The page is a dispatcher's app for the fleet that
[samp_fleet](/txt/exe/samp_fleet/README.md) simulates, drawn the way a
ride-hailing app draws its drivers.  The map draws the city's streets, the ones
the simulator drives on, and each vehicle is a car that moves smoothly between
its positions.  Each geofence has a callout that counts the cars inside it, and
it flashes when a car enters or leaves.  A sheet beside the map lists the
alerts, and every car with the geofence it drives to.  Click a car to see its route, and follow it.

The page reads two streams over the gateway that serves it.  The positions come
from `/public/fleet/pos`, whichever language's simulator or MQTT client wrote
them.  The zones, each vehicle's zone and the alerts come from `/public/imdb`,
where [samp_geo](/txt/exe/samp_geo/README.md) writes its table.  So the page
draws the geofences samp_geo was started with, and it holds no code of either
program.

x2ui serves the build at `/demo/fleet/`, and the Fleet geofence app shows it
in its Map tile.  [Fleet geofence](/txt/x2ui/geo.md) says what to watch.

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
vehicles and the alerts.  `samp_fleet -stop -initdir:temp/fleet` ends the fleet.
