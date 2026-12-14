## Courier fleet - Watching a local courier's vans deliver
<a href="#courier-fleet"></a>

This dashboard shows a local courier with a dozen vans.  Each van reports its
position as a JSON record on `/public/fleet/pos`, with a vehicle `id`, a time,
a `lat` and a `lon`.  `samp_geo` reads the positions and checks each against
seven zones, circles around the depot and six delivery areas.  It writes the
van's row to `/public/imdb`, an alert row when a van enters or leaves a zone,
and a delivery row when a van enters the area its trip drives to.
[samp_geo](/txt/exe/samp_geo/README.md) describes the output.

Four readers use these records, each in a delivery business's words:

- The map is the customer's tracking page.
- The lookup by key answers support's question, "where is van 3 right now?".
  `/public/imdb` is a keyed stream, so the Redis front end answers
  `GET public.vehicle:3` with the van's row.
- The delivery records are the rows a Postgres subscriber receives, one per
  delivery.  The shop pays per delivery and is charged from these records, so
  samp_geo keys each by its trip and writes it once.
- The reports, such as the on-time rate, read the same rows over Kafka.

The sample has zones, so a record says a van entered its delivery area.  It
writes the records, and charging the shop is the work of whatever reads them.

### What to click and what to watch
<a href="#what-to-click-and-what-to-watch"></a>

Sign in as root on the Connect dashboard, then press play on the Demo tile.
Each step types its command into the node shell beside it.

The first steps find the gateway's ports, create the streams and start the
reader as a user process.  The drive step runs twelve simulated vans for two
minutes.  Each van drives along the city's streets from the depot to a delivery
area and back, and a trip takes about a minute.  The Map tile is the courier's
dispatch page.  Each zone is a geofence with a callout that counts the vans
samp_geo places inside it, and it flashes when a van enters or leaves.

Click a van to track it, and press Customer view under its card to see the
tracking page as that van's customer does: the one van, where it drives, and
when it is due.  Type a van's number beside "Where is van" to read its row by
key.  A delivery joins the delivery records when its van enters its area.  The
panel on the right counts it as on time when the van entered by the due time,
and draws a bar per area.  A van that crosses another area on its way adds a
line to the area activity and no delivery record.

The next step sends a hundred positions a second, five times the first rate.
The vans drive at the same speed, and each reports its position five times as
often.  The step after it returns to the first rate.  The last steps read what
the page shows with stock clients: `redis-cli` reads van 3's row by key, and
`kcat` reads the delivery records as a Kafka topic and reports the on-time
rate.  A Postgres subscriber needs a database server, so
[samp_fleet](/txt/exe/samp_fleet/README.md#subscribing-postgres) shows that
reader.

The map reads the same two streams as the tiles below it.  The Vehicles tile
shows one row per van, the newest position of each, as the reader's table
holds it.  The Deliveries tile shows one row per delivery.  The Alerts tile
shows one row per alert, a van entering or leaving a zone.  The Positions tile
shows every position as it arrived.
[tssamp_fleet](/txt/custom/tssamp_fleet/README.md) runs the map on its own.

The reader checkpoints as it reads, so a second run of the script continues
the same table.
