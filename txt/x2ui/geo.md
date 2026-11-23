## Fleet geofence - Watching samp_geo place vehicles in zones
<a href="#fleet-geofence"></a>

This dashboard shows `samp_geo`, which reads vehicle positions and keeps a table
of where each vehicle is.  A position is a JSON record on `/public/fleet/pos`,
with a vehicle `id`, a time, a `lat` and a `lon`.  The reader checks it against
three zones, circles named depot, harbor and square, and writes the vehicle's
row to `/public/imdb`.  A vehicle that enters or leaves a zone adds an alert
row.  `/public/imdb` is a keyed stream, so each row is also a key, which the
Redis front end answers with `GET public.vehicle:<id>`.
[samp_geo](/txt/exe/samp_geo/README.md) describes the output.

### What to click and what to watch
<a href="#what-to-click-and-what-to-watch"></a>

Sign in as root on the Connect dashboard, then press play on the Demo tile.
Each step types its command into the node shell beside it.

The first steps create the streams and start the reader as a user process.
The drive step runs ten simulated vehicles for a minute.  The Map tile is a
dispatcher's app, drawn the way a ride-hailing app draws its drivers.  Each
vehicle is a car that drives along the city's streets, from one zone to
another, and each zone is a geofence with a callout that counts the cars
samp_geo places inside it.  A geofence flashes when a car enters or leaves it,
and the alert joins the list in the sheet beside the map.  Click a car to see its route
and follow it.  The next step sends a hundred positions a second,
five times the first rate.  The cars drive at the same speed, and each car
reports its position five times as often.  The step after it returns to the
first rate.

The map reads the same two streams as the tiles below it.  The Vehicles tile
shows one row per vehicle, the newest position of each, as the reader's table
holds it.  The Alerts tile shows one row per alert, a vehicle entering or
leaving a zone.  The Positions tile shows every position as it arrived.
[tssamp_fleet](/txt/custom/tssamp_fleet/README.md) runs the map on its own.

The reader checkpoints as it reads, so a second run of the script continues
the same table.
