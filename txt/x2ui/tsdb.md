## TimeSeries: Energy Grid - Backtesting an alert rule on a year of grid data, then crashing it live
<a href="#timeseries-energy-grid"></a>

Every on-call team guesses its alert thresholds and learns at 3 am that a rule
is noisy.  This demo answers "how often would this rule have paged me last
year?" in a few seconds, on a year of real data.  The process that ran the
backtest keeps alerting live, and a crash in the middle of an alert still
leaves one alert on the alert stream.

The data is the frequency of Great Britain's grid, one point every 15 seconds,
about 2 million points a year, beside a million more of generation by fuel.  The grid runs at 50 Hz, and the frequency dips when a power
station trips.  The same rule, a line and a time below it, fits any series
that dips, such as free disk space.

### What to click
<a href="#what-to-click"></a>

Sign in on Connect with the root token that `bin/x2cfg -token -user:root`
prints on the cluster host, then press play in the Demo tile, or run the steps
one by one.

1. Load the year.  The Frequency chart fills from the left as the daily bars
   land.
2. Backtest a noisy rule, `rule a '<49.9 for 30s'`.  It reads the year in a few
   seconds and reports how often it would have fired.
3. Tighten it, `rule b '<49.8 for 5s'`, so it fires on the real dips.
4. Replay the 9 August 2019 blackout at 12x, stamped with today's clock, so the
   rule takes it as live points.  The Live chart draws the fall to 48.8 Hz
   beside the grid now, and rule b, the process that ran the backtest, fires.
5. Kill rule b in the middle of the dip.  x2sup restarts it from its last
   checkpoint, so it reads the dip again.  The alert stream still holds one
   start and one end, while a pager called from inside the rule pages twice.
   A shadow replay from a pin taken before the drill writes the same records.
6. Your turn: zoom.  The Frequency chart draws the 8 hours around rule b's
   worst alert.  Drag across any chart to zoom in, down to a bar a second, and
   double-click it to zoom out; the chart's title names the resolution it
   reads.

Times are UTC.  The points come every 15 seconds, so a rule's `for` counts in
steps of 15 seconds, and an alert ends at the first point back inside the
line.  On the 12x drill, `for 5s` is a minute of 2019.

### What it shows against Prometheus, Influx and Flink
<a href="#what-it-shows-against-prometheus-influx-and-flink"></a>

- Prometheus and Influx alert rules start from now, and a backtest is a
  separate batch job over another store.  Here the rule reads the stored year
  and then the live points, in one order, in one process.
- A Flink job that calls a pager fires again after a restart.  An X2 userproc
  processes the log exactly once: the alert is a record at a position in the
  log, so every subscriber over MQTT, Kafka or NATS gets it once.
- Any checkpointed reader replays as a shadow from a pin and compares, with no
  reconciliation job.
- One binary does the storage, the rollups, the rule and the protocols.

### Data and attribution
<a href="#data-and-attribution"></a>

Contains BMRS data © Elexon Limited copyright and database right 2026, from
Elexon's Insights API, under the
[BMRS data licence](https://www.elexon.co.uk/data/balancing-mechanism-reporting-agent/copyright-licence-bmrs-data/).
The 2019 drill replays NESO's one-second system frequency: supported by
National Energy SO Open Data, under the NESO Open Data Licence.

The sample's options, setup and storage are in
[samp_tsdb](/txt/exe/samp_tsdb/README.md).
