## x2sync - X2 - Sync append-only files between a local directory and x2 streams


### Syntax
<a href="#syntax"></a>
```usage
x2sync: X2 - Sync append-only files between a local directory and x2 streams
Usage: x2sync [-src:]<string> [-dst:]<string> [options]
    OPTION           TYPE    DFLT    COMMENT
    -in              string  "data"  Input directory or filename, - for stdin
    [src]            string          Source: a local file or directory, or x2:<path>
    [dst]            string          Destination: x2:<path>, or a local directory
    -block_kb        int     60      Largest block in one message, KB; must fit the cluster's payload allowance
    -close                   Y       Send a short tail when a writer closes the file
    -idle_sec        double  1.0     Send a short tail once a file has not grown for this long, sec (0: never)
    -follow                  Y       Keep syncing new data; N: sync what exists and exit
    -gw              string  ""      X2 gateway address(es), comma-separated (empty: every gateway node)
    -tlsconf         string  ""      TLS configuration to use
    -conn_timeout    double  10.0    Connect timeout, sec (0 - system-defined)
    -conn_backoff    double  10.0    Least time between two dials of one gateway, sec (0-immediate)
    -conn_max_retry  int     6       Passes over the gateway set per outage; 0 tries each gateway once, then exits
    -token           string  ""      Present this token outright, instead of finding one for -user
    -user            string  ""      Authenticate as this principal, using a stored token
    -r                               Authenticate as root; shorthand for -user:root
    -q                               Quiet mode (don't print 'connected', 'disconnected' etc)
    -verbose         flag            Verbosity level (0..255); alias -v; cumulative
    -debug           flag            Debug level (0..255); alias -d; cumulative
    -trace           string  ""      Trace expression: log categories to enable, as category[:filter],...
    -help                            Print help and exit; alias -h
    -version                         Print version and exit
    -signature                       Show signatures and exit; alias -sig
```

### Overview
<a href="#overview"></a>

x2sync copies append-only files between a local directory and x2 streams, and
keeps copying as the files grow.  Files only grow, so each side sends or writes
the bytes past what the other already holds, and the stream is both the
transport and the durable record of what was sent.

Name the x2 side with an `x2:` prefix, and the argument order picks the
direction:

```bash
x2sync /data/pcap x2:/public/pcap        # send: local files to streams
x2sync x2:/public/pcap /restore/pcap     # receive: streams to local files
```

A file at `<relpath>` under the local directory corresponds to the stream
`<prefix>/<relpath>`.  A single file as the source is sent alone, to
`<prefix>/<name>`.

### What a stream holds
<a href="#what-a-stream-holds"></a>

Every message on a synced stream is an `x2.FileBlock`: the offset of a block of
the file, and the bytes of that block.  The length of the block is the length of
the payload.  Concatenate the payloads of a stream in order and you get the
file, byte for byte.

A block is at most `-block_kb` long, and the limit has to fit the cluster's
payload allowance: a client may submit `maxpayload` less 320 bytes, which is
65216 on the shipped topologies.  The default of 60 leaves room for the block
and the envelope around it.  Megabyte blocks need a topology with a larger
`maxpayload`.

### When bytes are sent
<a href="#when-bytes-are-sent"></a>

The sender watches the tree with inotify.  Growth sends every full block at
once.  The shorter tail of a file waits until one of three things happens:

- a writer closes the file, with `-close` (the default);
- the file has not grown for `-idle_sec` seconds;
- the run is `-follow:N`, which sends everything that exists and exits.

`-idle_sec` is 1 by default, and the timer restarts on every write.  So a file
whose writer pauses reaches its copy about a second later.  A writer that adds a
little more often than once per `-idle_sec` never lets the timer fire, and its
tail waits for a full block or for the file to close.

### Restarting either side
<a href="#restarting-either-side"></a>

Neither side keeps local state.  A restarted sender opens each stream in append
mode, reads the last block back, and continues at that block's offset plus its
length.  A block sent twice across the restart lands once, because append mode
drops a seq that already landed.

A restarted receiver reads each stream from its first block and skips the bytes
its local file already holds.  A block that starts past the end of the local
file means the stream has a gap, and x2sync reports `x2sync.fail` for that
file.  So does a local file that shrank below what its stream holds, since an
append-only copy cannot follow a truncation.

A file replaced by rename is not detected: the copy keeps following the file the
name held when x2sync first opened it.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

#### -src -- Source: a local file or directory, or x2:<path>
<a href="#-src"></a>

#### -dst -- Destination: x2:<path>, or a local directory
<a href="#-dst"></a>

#### -block_kb -- Largest block in one message, KB; must fit the cluster's payload allowance
<a href="#-block_kb"></a>

#### -close -- Send a short tail when a writer closes the file
<a href="#-close"></a>

#### -idle_sec -- Send a short tail once a file has not grown for this long, sec (0: never)
<a href="#-idle_sec"></a>

#### -follow -- Keep syncing new data; N: sync what exists and exit
<a href="#-follow"></a>

#### -gw -- X2 gateway address(es), comma-separated (empty: every gateway node)
<a href="#-gw"></a>

#### -tlsconf -- TLS configuration to use
<a href="#-tlsconf"></a>

#### -conn_timeout -- Connect timeout, sec (0 - system-defined)
<a href="#-conn_timeout"></a>

#### -conn_backoff -- Least time between two dials of one gateway, sec (0-immediate)
<a href="#-conn_backoff"></a>

#### -conn_max_retry -- Passes over the gateway set per outage; 0 tries each gateway once, then exits
<a href="#-conn_max_retry"></a>

#### -token -- Present this token outright, instead of finding one for -user
<a href="#-token"></a>

#### -user -- Authenticate as this principal, using a stored token
<a href="#-user"></a>

#### -r -- Authenticate as root; shorthand for -user:root
<a href="#-r"></a>

#### -q -- Quiet mode (don't print 'connected', 'disconnected' etc)
<a href="#-q"></a>
