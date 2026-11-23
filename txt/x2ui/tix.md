## Tickets - Watching samp_tix sell each seat of a concert once
<a href="#tickets"></a>
This dashboard shows `samp_tix`, the box office of a concert by NOVA, a band
the demo made up.  The hall has 1000 seats, numbered from the stage outward.
A fan or a robot asks for a seat by writing a request on `/public/tix/req`.
The box office reads the requests in the order the stream holds them and sells
each seat to the first request that names it free.  It writes one reply per
request on `/public/tix/reply`, and each sale on the keyed stream
`/public/tix/seat`.  [samp_tix](/txt/exe/samp_tix/README.md) describes the
program.

The order of the request stream decides every race.  Two fans who click one
seat in the same instant write two requests, and the stream puts one before
the other, so the first gets the seat and the second gets a refusal.  No seat
has two owners, and the hall needs no lock to keep it so.

### What to click and what to watch
<a href="#what-to-click-and-what-to-watch"></a>
Sign in as root on the Connect dashboard, then press play on the Demo tile.
Each step types its command into the node shell beside it.

The first steps create the streams and open the box office as a user process.
The reset step then opens a new sale: it writes a reset to the request stream,
the box office frees every seat, and the hall clears, so each play of the Demo
starts from an empty hall.  The Hall tile is the concert's own page.  Click a seat to buy it, or press
Best free seat.  Your seat turns yellow, and the page says which seat you hold.
Open the page in a second window, or on a phone, and reach for the same seat
from both: one window gets it, and the other says the seat is taken.  On a
phone the first tap zooms into a stand, and the second buys.

The rush step sends 600 robots, each asking for the best free seat.  The hall
fills in a wave from the stage, since the best free seat is the free seat
nearest it.  The Seat sold chart draws the seat each reply sold: the numbers
climb as the wave moves out.

The crash step kills the box office in the middle of the sale, and the hall
stops changing.  The next 600 robots still write their requests, which wait on
the stream.  The restart step starts the box office again.  It restores the
sold seats from its last checkpoint, reads the requests from there, and
catches up until the hall is sold out.

The count step reads every reply back and counts the seats sold since the last
reset.  It finds 1000, none of them twice, and the Sold twice count on the Hall tile, which the
page keeps from the replies it reads, reads 0.  Every request and reply stays
on its stream, so anyone can count the sale again.

The last step closes the box office, and the hall keeps the sale on screen
until the next play, whose reset step clears it.
