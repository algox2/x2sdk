## tssamp_agg - The samp_agg page: click buttons, and the counts samp_agg makes of each window


### Description
<a href="#description"></a>
The page is a product-analytics dashboard of a small web site, whose backend is
[samp_agg](/txt/x2sdk/samples/samp_agg.md).  A click is a pageview.  Each link
of the demo site in the dashboard writes a click on its page to
`/public/clicks`, stamped with the time it
happened, or with the latest click's time when an earlier click was stamped
ahead of the clock.  samp_agg counts the clicks per page in windows of 15 seconds, and
writes each count to `/public/clickstat` when the window closes.

A window closes on the clicks' own times.  So the page shows the open window
twice: the clicks it holds, which the page tallies itself, and a bar of how far
the clock on the wall has gone through it.  The window closes at the first click
stamped past its end, and its counts then join the table of windows that
samp_agg counted.

A late click is stamped inside the window before the open one.  When that
window has closed, samp_agg writes the click to `/public/clickstat` as late,
and the page lists it.

The page holds no code of samp_agg.  It waits until the Demo script's first
step has made the streams.  Inside x2ui the page writes as principal `ui`, so
that step also grants `ui` write on `/public/clicks`.  x2ui serves the build at
`/demo/agg/`, and the Click counter app shows it in its Clicks tile.
[Click counter](/txt/x2ui/agg.md) says what to watch.

### Running it
<a href="#running-it"></a>
The sources are in ts/samp_agg.  `abt_ts -build` installs the package and
builds `dist/`.  abt builds nothing here, and the namespace carries the
sources' license.

To run the page on its own, serve it against a running cluster, and start
samp_agg in it:

```bash
AGG_GW=127.0.0.1:<httpport> pnpm -C ts/samp_agg dev
X2INITDIR=<instance> pnpm -C ts/samp_agg check
```

Open `http://127.0.0.1:5190/`.  The check starts samp_agg as userproc `clicks`,
as root in the instance that X2INITDIR names, unless it runs already, after it
makes the streams and grants `ui` write as the Demo script does.  It then
clicks the page in a headless Chrome, and checks that samp_agg counts what the
page tallied and writes the late click.
