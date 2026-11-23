## samp_tix - Sample box office: sells each seat of a concert once, in request stream order
<a href="#samp_tix"></a>
samp_tix is the box office of a concert and its buyer in one program.  With
`-serve` it reads requests from the request stream, sells each seat once, and
writes one reply per request to the reply stream.  Without `-serve` it asks for
one seat, waits for the reply, and prints it.  With `-sim` it prints robot
requests for `x2write`.

The hall has `-nseat` seats, numbered from 1 nearest the stage.  A request
names a seat, or seat 0 for the best free seat, the free seat with the lowest
number.  The first request to name a free seat gets it.  A request for a taken
seat, and every request once the hall is sold out, gets a reply with `ok:N` and
seat 0.  The box office writes each sale to a keyed stream as well, with the
seat number as the key, so a page can draw the hall from a snapshot read of the
keys and follow it.

Run the box office as a native-api userproc.  It checkpoints the sold seats,
and a restart resumes from the last checkpoint and writes the same replies at
the same positions, so no seat sells twice:

```bash
x2cli -r <<EOF
path /public/tix -create -t:dir
path /public/tix/req /public/tix/ctl -create -parent:/sys/txn/part-1
path /public/tix/reply /public/tix/state -create
path /public/tix/seat -create -keyed
acl /public/tix/ctl -addperm:all:-w
acl /public/tix/reply -addperm:all:-w
acl /public/tix/seat -addperm:all:-w
acl /public/tix/state -addperm:all:-w
userproc tix -t:native-api -create -cmd:'samp_tix -serve -ckpt_every:1000'
EOF
samp_tix -r -seat:3 -client:ann
samp_tix -sim -nmsg:5000 -rate:2500 -client:bot | x2write -r -q -payload:x2msg /public/tix/req
```

The buyer prints its reply and exits 0, a refused request included:

```
ams.SampTixReplyMsg  nonce:1794830000000000000  want:3  seat:3  ok:Y  client:ann
```

A request that gets no reply within `-timeout` exits 1, and its
`samp_tix.timeout` line says with `sent:` whether the request went out.  A sent
request is on the request stream, and the box office answers it once it runs.
An unsent one never reached the stream, as when the streams do not exist yet.

Open a new sale with a reset.  `samp_tix -r -reset` writes a reset to the
control stream, and the box office frees every seat when it reads it: it
deletes each sold seat's key from the seat stream and echoes the reset on the
reply stream, among the replies.  A reader of the replies clears its hall when
it meets the reset, and the streams keep every sale before it.  The sender
prints the echo and exits 0:

```
ams.SampTixResetMsg  nonce:1794830000000000000  client:ops
```

A reset counts only from the control stream, and the box office passes over a
reset that arrives on the request stream.  Role `all`, which holds every
principal anon included, may write any stream under /public, so deny it write
on the control stream and on the box office's outputs, as the `acl` lines above
do.  A buyer then asks for a seat on the request stream, and only root clears
the hall or writes a reply.  Put the two
streams on one partition, as `-parent` does above, since the box office reads
its inputs in the order of the partition they share, and a restart then
replays them the same way.

### Syntax
<a href="#syntax"></a>
```usage
samp_tix: Sample box office: sells each seat of a concert once, in request stream order
Usage: samp_tix [options]
    OPTION       TYPE    DFLT                 COMMENT
    -serve                                    Run as the box office: read requests in order, sell seats, write replies
    -sim                                      Print robot requests for the best free seat, for x2write -payload:x2msg
    -reset                                    Free every seat, as a new sale opens, by a reset on the control stream
    -req         string  "/public/tix/req"    Request stream
    -ctl         string  "/public/tix/ctl"    Control stream: an operator writes the resets the box office takes
    -reply       string  "/public/tix/reply"  Reply stream
    -seatout     string  "/public/tix/seat"   (with -serve) Keyed stream of sold seats; empty writes none
    -proc        string  ""                   How this process attaches: <proc_id>, or a key:value list
    -cut         string  "/cut/tix"           (with -serve) Cut entry the box office stands on; a restart resumes from it
    -snap        string  "/public/tix/state"  (with -serve) Stream the box office writes its snapshot of sold seats to
    -ckpt_every  int     0                    (with -serve) Take a checkpoint every N records read; 0 = never
    -nseat       int     1000                 (with -serve) Seats in the hall, numbered from the stage outward
    -client      string  "cli"                Name the request is made under; with -sim, the prefix of each robot name
    -seat        int     0                    Seat to ask for; 0 asks for the best free seat
    -nmsg        int     5000                 (with -sim) Robot requests to print before exiting
    -rate        double  1000.0               (with -sim) Robot requests per second
    -timeout     double  10.0                 Seconds to wait for the reply
    -gw          string  ""                   X2 gateway address(es), comma-separated (empty: every gateway node)
    -r                                        Authenticate as root
    -tlsconf     string  ""                   TLS configuration to dial the gateway with
    -verbose     flag                         Verbosity level (0..255); alias -v; cumulative
    -debug       flag                         Debug level (0..255); alias -d; cumulative
    -trace       string  ""                   Trace expression: log categories to enable, as category[:filter],...
    -help                                     Print help and exit; alias -h
    -version                                  Print version and exit
    -signature                                Show signatures and exit; alias -sig
```

### Options
<a href="#options"></a>
#### -serve -- Run as the box office: read requests in order, sell seats, write replies
<a href="#-serve"></a>

#### -sim -- Print robot requests for the best free seat, for x2write -payload:x2msg
<a href="#-sim"></a>
Robot N is named `-client` followed by N, as in `bot17`, and asks once.  The
robots need no connection: the pipe into `x2write` carries their requests to
the request stream.

#### -reset -- Free every seat, as a new sale opens, by a reset on the control stream
<a href="#-reset"></a>

#### -req -- Request stream
<a href="#-req"></a>

#### -ctl -- Control stream: an operator writes the resets the box office takes
<a href="#-ctl"></a>

#### -reply -- Reply stream
<a href="#-reply"></a>

#### -seatout -- (with -serve) Keyed stream of sold seats; empty writes none
<a href="#-seatout"></a>
Each record is an `x2.KeyedMsg` whose key is the seat number and whose payload
is an `ams.SampTixSeatMsg` naming the buyer.  Create the stream with
`path <stream> -create -keyed`, which indexes it by key, before the box office
starts.

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

#### -cut -- (with -serve) Cut entry the box office stands on; a restart resumes from it
<a href="#-cut"></a>

#### -snap -- (with -serve) Stream the box office writes its snapshot of sold seats to
<a href="#-snap"></a>

#### -ckpt_every -- (with -serve) Take a checkpoint every N records read; 0 = never
<a href="#-ckpt_every"></a>

#### -nseat -- (with -serve) Seats in the hall, numbered from the stage outward
<a href="#-nseat"></a>

#### -client -- Name the request is made under; with -sim, the prefix of each robot name
<a href="#-client"></a>

#### -seat -- Seat to ask for; 0 asks for the best free seat
<a href="#-seat"></a>

#### -nmsg -- (with -sim) Robot requests to print before exiting
<a href="#-nmsg"></a>

#### -rate -- (with -sim) Robot requests per second
<a href="#-rate"></a>

#### -timeout -- Seconds to wait for the reply
<a href="#-timeout"></a>

#### -gw -- X2 gateway address(es), comma-separated (empty: every gateway node)
<a href="#-gw"></a>

#### -r -- Authenticate as root
<a href="#-r"></a>

#### -tlsconf -- TLS configuration to dial the gateway with
<a href="#-tlsconf"></a>
