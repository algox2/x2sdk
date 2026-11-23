## Click counter - Watching samp_agg count clicks per window
<a href="#click-counter"></a>

This dashboard shows `samp_agg`, which counts the clicks on each page of a web
site in every 15 seconds.  Each click is a record on `/public/clicks`, stamped
with the time it happened.  The counter reads the stream and writes one count
per page on `/public/clickstat` when a window closes.  A window closes when a
click arrives stamped past its end.  [samp_agg](/txt/x2sdk/samples/samp_agg.md)
walks through the code.

### What to click and what to watch
<a href="#what-to-click-and-what-to-watch"></a>

Sign in as root on the Connect dashboard, then press play on the Demo tile.
Each step types its command into the node shell beside it.

The first steps create the streams and start the counter as a user process.
The next step writes three clicks from the next 15-second boundary on.  The
third click is stamped 20 seconds in, so it closes the first window, and the
Windows tile shows one count for `/help` and one for `/home`.

The Clicks tile is an analytics dashboard of a small web site, and samp_agg is
its backend.  A click is a pageview: each link of the demo site writes one,
stamped now.  After the script's steps, which stamp pageviews ahead of the
clock, the page stamps a pageview at the latest one, so it counts in the open
window.  The trend draws the pageviews per page over the last windows,
and its dashed last segment is the open window, which the page tallies itself.
The window closes at the first pageview stamped past its end, and its counts
then join the bar chart and the table of windows that samp_agg counted.  A late
pageview is stamped inside the window before the open one, and samp_agg lists
it as late once that window has closed.  [tssamp_agg](/txt/custom/tssamp_agg/README.md)
runs the page on its own.

The minute of clicks writes about two clicks a second on four pages.  Each
window closes as the clicks pass its end, and the Windows tile gains one count
per page for it.  The Counts chart draws each page's count at the end of its
window, so a busy page stands above the others.  The Clicks tile shows every
click that went in.  The last step
stops the counter.  It checkpoints as it reads, so a run of the script again
continues from where it stopped.
