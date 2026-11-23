## tssamp_tix - The samp_tix page: the concert hall, where a fan buys a seat and watches every seat sell


### Description
<a href="#description"></a>
The page is the hall of a concert whose box office is
[samp_tix](/txt/exe/samp_tix/README.md).  It draws the stage, the floor of 200
seats and eight stands of 100, and colors each seat by who holds it: free, a
robot, a fan on some page, or this page.  A click on a seat writes a request
for it on `/public/tix/req`, and Best free seat writes a request for seat 0.
Each request names the page and a nonce of its own.

samp_tix answers every request with a reply on `/public/tix/reply`, in the
order the request stream holds them.  The page reads every reply from the
first, so it draws the whole hall however late it opens.  A sale flashes its
seat, and a refused request for a named seat pulses that seat red.  The page
counts the sales itself, and Sold twice counts the replies that sold a seat
another reply had already sold, which the box office never writes.  The answer
to the page's last request stays on screen for ten seconds, and My requests
lists the page's requests, newest first: each seat asked for, and whether it
came back yours, taken by someone first, sold out, or still waiting.  A reset
among the replies, which the box office echoes as a new sale opens, empties the
hall and the counts.  A request that waits five seconds for its reply says
that the box office is not running.

On a screen narrower than 720 pixels the first tap on the hall zooms into the
tapped section, and the next tap buys a seat in it.

The page holds no code of samp_tix and knows the seats only by number: it
places the numbers itself, from the stage outward, in the order the box office
sells the best free seat.  It waits until the Demo script's first step has made
the streams.  Inside x2ui the page writes as principal `ui`, so that step also
grants `ui` write on `/public/tix/req`.  x2ui serves the build at `/demo/tix/`,
and the Tickets app shows it in its Hall tile.  [Tickets](/txt/x2ui/tix.md)
says what to watch.

### Running it
<a href="#running-it"></a>
The sources are in ts/samp_tix.  `abt_ts -build` installs the package and
builds `dist/`.  abt builds nothing here, and the namespace carries the
sources' license.

To run the page on its own, serve it against a running cluster in which the
streams exist and the box office runs:

```bash
TIX_GW=127.0.0.1:<httpport> pnpm -C ts/samp_tix dev
```

Open `http://127.0.0.1:5194/`.  Without TIX_GW the dev server relays to the
first http gateway that `bin/x2cfg -p` prints for the instance X2INITDIR names.
