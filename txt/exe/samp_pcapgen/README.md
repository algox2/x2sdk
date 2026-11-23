## samp_pcapgen - Sample: one host's pcap capture of a seeded synthetic x2 exchange
<a href="#samp_pcapgen"></a>
samp_pcapgen writes what tcpdump on one of two hosts would capture of an x2
exchange: a client at 10.0.0.5 publishing to a gateway at 10.0.0.9:8850.
`-side:client` writes the client's capture and `-side:gateway` the gateway's.
Both sides draw the same exchange from `-seed`, so two hosts given one seed
write the two halves of one conversation without talking to each other.

Each request is a publish of one record, answered by an ack:

| time | clock   | event |
| ---- | ------- | ----- |
| t1   | client  | the publish leaves the client |
| t2   | gateway | it arrives, 40us later |
| t3   | gateway | the ack leaves, after a service time of 50us to 950us |
| t4   | client  | the ack arrives, 40us later |

The gateway's clock reads `-offset_ns` ahead of the client's.  A publish that
`-drop_pct` says the gateway's capture misses appears in the client's capture
alone and gets no ack, and the gateway's capture of that flow shows a gap.

With `-t0_ms:0`, the default, the first request is sent now and each frame is
written as the clock reaches its capture time, so `-out` grows the way a live
capture does.  `-nreq:0` keeps it going until the process is stopped.  With a
time given, the whole capture of `-nreq` requests is written at once:

```bash
samp_pcapgen -side:client  -seed:7 -nreq:20 -t0_ms:1791806400000 -offset_ns:2500000 -out:a.pcap
samp_pcapgen -side:gateway -seed:7 -nreq:20 -t0_ms:1791806400000 -offset_ns:2500000 -out:b.pcap
x2snf -srvport:x2:8850 -in_file:a.pcap      # each ack timed on the client's clock
```

Every capture is in microsecond pcap format with ethernet link headers, which
tcpdump, wireshark and x2snf read.

### Syntax
<a href="#syntax"></a>
```usage
samp_pcapgen: Sample: one host's pcap capture of a seeded synthetic x2 exchange
Usage: samp_pcapgen -out:<string> [options]
    OPTION      TYPE    DFLT      COMMENT
    -in         string  "data"    Input directory or filename, - for stdin
    -out        string            Capture file to write; it grows as frames are captured
    -side       string  "client"  Host whose capture to write: client or gateway
    -seed       int     1         Seed both hosts draw the exchange from
    -nreq       int     0         Requests to write before exiting; 0 = forever
    -rate       double  1000      Requests per second
    -offset_ns  int     0         How far the gateway's clock reads ahead of the client's, ns
    -drop_pct   double  0         Percent of publishes the gateway's capture misses
    -t0_ms      int     0         Time of the first request, ms since epoch; 0 = now, paced by the clock
    -verbose    flag              Verbosity level (0..255); alias -v; cumulative
    -debug      flag              Debug level (0..255); alias -d; cumulative
    -trace      string  ""        Trace expression: log categories to enable, as category[:filter],...
    -help                         Print help and exit; alias -h
    -version                      Print version and exit
    -signature                    Show signatures and exit; alias -sig
```

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

#### -out -- Capture file to write; it grows as frames are captured
<a href="#-out"></a>

#### -side -- Host whose capture to write: client or gateway
<a href="#-side"></a>

#### -seed -- Seed both hosts draw the exchange from
<a href="#-seed"></a>

#### -nreq -- Requests to write before exiting; 0 = forever
<a href="#-nreq"></a>

#### -rate -- Requests per second
<a href="#-rate"></a>

#### -offset_ns -- How far the gateway's clock reads ahead of the client's, ns
<a href="#-offset_ns"></a>

#### -drop_pct -- Percent of publishes the gateway's capture misses
<a href="#-drop_pct"></a>

#### -t0_ms -- Time of the first request, ms since epoch; 0 = now, paced by the clock
<a href="#-t0_ms"></a>
