## x2write - X2 - Write client


### Syntax
<a href="#syntax"></a>
```usage
x2write: X2 - Write client
Usage: x2write [[-stream:]<string>] [options]
    OPTION           TYPE    DFLT              COMMENT
    -in              string  "data"            Input directory or filename, - for stdin
    -proc            string  ""                How this process attaches: <proc_id>, or a key:value list
    [stream]         string  ""                Stream regx name (empty=choose default)
    -mode            enum    x2_Openmode_lane  Open mode: lane (many writers), append (producer-sequenced), held or standby (read|lane|append|held|standby|parent)
    -replica         string  'A'               Append replica tag A/B/C (append mode): same tag preempts, distinct tags coexist
    -gw              string  "lb"              Comma-separated gateways, and a policy that chooses among them
    -conn_timeout    double  10.0              Connect timeout, sec (0 - system-defined)
    -tlsconf         string  ""                TLS configuration to use
    -conn_backoff    double  10.0              Least time between two dials of one gateway, sec (0-immediate)
    -conn_max_retry  int     6                 Passes over the gateway set per outage; 0 tries each gateway once, then exits
    -payload         enum    text              Payload type (text|x2msg|ssim|bin|trafmsg|keyval|seqmsg|avsc|avro|layout|openacr|metric)
    -max_batch_size  int     10000000          Max sent buffer size in bytes
    -progress        double  0.0               Print periodic progress reports at this interval, sec (0 - disable)
    -printacks               Y                 Print message acks
    -report                                    Print final report
    -in_file         string  "-"               input file, - for stdin
    -id              int     0                 Published ID
    -worker_id       int     0                 Published worker ID
    -fsid            string  ""                Expected FSID
    -test_sig        string  ""                (test only) override X2 protocol signature
    -del                                       (with -payload:ssim) publish each row as a delete
    -q                                         Quiet mode (don't print 'connected', 'disconnected' etc)
    -hb                      Y                 Ask for heartbeats and an idle deadline; -hb:N: none
    -hbtimeout       int     0                 Idle-drop deadline sec to ask for with -hb; 0 = framing default
    -token           string  ""                Present this token outright, instead of finding one for -user
    -user            string  ""                Authenticate as this principal, using a stored token
    -r                                         Authenticate as root; shorthand for -user:root
    -avsc            string  ""                With -payload:avro, the .avsc file holding the schema that encodes each record
    -layout          string  ""                File of gendb.msg and gendb.msgfield rows: the layouts of app messages
    -env             string  ""                Cluster an address -gw reaches; picks the stored token
    -verbose         flag                      Verbosity level (0..255); alias -v; cumulative
    -debug           flag                      Debug level (0..255); alias -d; cumulative
    -trace           string  ""                Trace expression: log categories to enable, as category[:filter],...
    -help                                      Print help and exit; alias -h
    -version                                   Print version and exit
    -signature                                 Show signatures and exit; alias -sig
```

### Choosing a gateway
<a href="#choosing-a-gateway"></a>

`-gw` is a comma-separated list, and each element is either a gateway or a
policy.  A gateway is written `host:port`, a node index `N`, one gateway proc
`N-P`, or a gateway's unix socket path, and several joined by `|` are one
element: `1-1|2|3-1` is x2gw-1-1, every gateway on node 2, and x2gw-3-1.  The
gateways named are the set x2write may use; naming none means every gateway of
the local instance.  A policy says how it chooses within that set:

| policy         | what x2write does |
| -------------- | ----------------- |
| `first`        | dials them in the order given; several gateways deal the streams over the set in turn |
| `random`       | starts at a random one and holds that one connection |
| `lb` (default) | starts at a random one, then moves once to the least loaded gateway |
| `home`         | opens a connection per gateway and puts each stream on its native gateway |

The native gateway of a stream is the one where a publish takes the shortest
path to its partition.  `lb` does not look for it, and `home` asks for it whatever the load, which
is what a run of few heavy writers wants.  On a node with several gateways,
`home` spreads the streams over those within `gwmoverate` of the least loaded.
Placing a stream prints one line:

```
x2write.gw_place  name:/public/p2  from:x2gw-0-0  to:x2gw-2-0  gw:home
```

A stream keeps its gateway for the run.  When that gateway's connection is lost
x2write pauses on the streams it carries, dials it again, and opens them there
once it answers, taking the sequence number the cluster holds:

```
x2write.gw_resume  name:/public/p2  to:x2gw-2-0  gw:home
```

When the gateway stays down past `-conn_max_retry` dials, x2write hands its
streams to another gateway of the set and resumes them there:

```
x2write.gw_handover  from:x2gw-2-0  to:x2gw-0-0  n_stream:1  comment:"the gateway did not answer; its streams move"
```

x2write keeps dialing the lost gateway, and once it answers, each stream it
carried drains on the gateway it was handed to and goes back:

```
x2write.gw_return  name:/public/p2  from:x2gw-0-0  to:x2gw-2-0  comment:"the stream's placement gateway answers again"
```

A gateway that refuses the connection is skipped for the next one in the list,
whatever the policy.  A test that wants the same gateway every run passes
`-gw:first`, or names one gateway.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

The value is a comma-separated list of key:value tokens, in which a bare token
is the proc id.  The keys are `id`, `prefix`, `in`, `out`, `nick`, `gw` and
`shadow`.  x2sup sets the option when it runs x2write as a native-api
userproc.

#### -stream -- Stream regx name (empty=choose default)
<a href="#-stream"></a>

#### -mode -- Open mode: lane (many writers), append (producer-sequenced), held or standby
<a href="#-mode"></a>

A `lane` open lets many writers share the stream.  The cluster merges their
records.  An `append` open publishes at the sequence numbers that
the producer assigns.  The cluster drops a record whose number it already
holds, so a resent record lands once.  A `held` open is an `append` open that
holds the stream.  The cluster refuses another session's open with the same
`-replica` tag until the holder closes.  A `standby` open is a `held` open that
waits instead of being refused: it is answered when the holder's hold ends, and
writes from where the holder stopped.  Run a warm standby this way
([gw.md](/txt/x2/gw.md#standby-append-a-writer-that-takes-over)).

#### -replica -- Append replica tag A/B/C (append mode): same tag preempts, distinct tags coexist
<a href="#-replica"></a>

#### -gw -- Comma-separated gateways, and a policy that chooses among them
<a href="#-gw"></a>

#### -conn_timeout -- Connect timeout, sec (0 - system-defined)
<a href="#-conn_timeout"></a>

#### -tlsconf -- TLS configuration to use
<a href="#-tlsconf"></a>

#### -conn_backoff -- Least time between two dials of one gateway, sec (0-immediate)
<a href="#-conn_backoff"></a>

#### -conn_max_retry -- Passes over the gateway set per outage; 0 tries each gateway once, then exits
<a href="#-conn_max_retry"></a>

#### -payload -- Payload type
<a href="#-payload"></a>

`-payload:avsc` registers Avro payload schemas: each input line is one schema
in JSON, which x2write stores on `/sys/schema` under its id, printing the id as
`x2write.schema`, and x2write exits once `/sys/schema` is committed past the
last of them.  Writing `/sys/schema` takes w on it, which root and admins hold
and the operator grants, and the gateway stores a schema only under its own id.

`-payload:avro` reads one JSON record per line and publishes each as an
`x2.AvroMsg`, encoded by the schema in the file `-avsc` names
([msgschema.md](/txt/x2/msgschema.md#writing-avro-records)).

```bash
jq -c . fill.avsc | x2write -r -payload:avsc -printacks:N -in_file:-
printf '{"qty":8}\n' | x2write -payload:avro -avsc:fill.avsc -stream:/public/fills -in_file:-
```

`-payload:layout` registers the layout of an app's openacr message: each input
line names a ctype of the file `-layout` names, a file of its `gendb.msg` and
`gendb.msgfield` rows.  x2write stores the layout on `/sys/schema`, asks the
office for the layout's type number on the cluster, and prints the id and the
number.  `-payload:openacr` reads one message per line in ssim form, encodes it
by its layout, and publishes it with the layout's number, which it asks for
before it reads its input.  A field the line leaves out is zero, and a line
naming a field the layout lacks, or a value its field cannot hold, is skipped
with `x2write.ignore`
([msgschema.md](/txt/x2/msgschema.md#writing-an-app-s-openacr-messages)).

```bash
echo ams.SampMengNewOrderReqMsg | x2write -payload:layout -layout:order.ssim -printacks:N -in_file:-
echo 'ams.SampMengNewOrderReqMsg  qty:5  user:9' | x2write -payload:openacr -layout:order.ssim -stream:/public/orders -in_file:-
```

`-payload:metric` publishes metrics through the session instead of records: each
input line is an `x2write.Metric`, and x2write opens no stream.  The first line of
a name defines the metric with that line's `type`, `unit` and `label` tuple, every
line sets its `value`, and `undef:Y` retires it.  The gateway keeps the metric
under the head `client.` and the principal, as `client.<principal>.<metric>`, so the
name is `<client>.<name>`, and the principal needs `w` on `/sys/cap/metric`
([client metrics](/txt/protocol/x2/README.md#client-metrics)).  The metrics live
while the input does, and retire with the session when x2write ends.  At the end of its
input x2write waits until the gateway has handled the last line, so a definition the
gateway refuses is printed before x2write exits.

```bash
(echo "x2write.Metric  metric:job.depth  value:7  label:job_depth"; sleep 60) | x2write -r -payload:metric
```

#### -max_batch_size -- Max sent buffer size in bytes
<a href="#-max_batch_size"></a>

#### -progress -- Print periodic progress reports at this interval, sec (0 - disable)
<a href="#-progress"></a>

#### -printacks -- Print message acks
<a href="#-printacks"></a>

#### -report -- Print final report
<a href="#-report"></a>

#### -in_file -- input file, - for stdin
<a href="#-in_file"></a>

#### -id -- Published ID
<a href="#-id"></a>

#### -worker_id -- Published worker ID
<a href="#-worker_id"></a>

#### -fsid -- Expected FSID
<a href="#-fsid"></a>

#### -test_sig -- (test only) override X2 protocol signature
<a href="#-test_sig"></a>

#### -del -- (with -payload:ssim) publish each row as a delete
<a href="#-del"></a>

#### -q -- Quiet mode (don't print 'connected', 'disconnected' etc)
<a href="#-q"></a>

#### -hb -- Ask for heartbeats and an idle deadline; -hb:N: none
<a href="#-hb"></a>

#### -hbtimeout -- Idle-drop deadline sec to ask for with -hb; 0 = framing default
<a href="#-hbtimeout"></a>

#### -token -- Present this token outright, instead of finding one for -user
<a href="#-token"></a>

#### -user -- Authenticate as this principal, using a stored token
<a href="#-user"></a>

#### -r -- Authenticate as root; shorthand for -user:root
<a href="#-r"></a>

#### -avsc -- With -payload:avro, the .avsc file holding the schema that encodes each record
<a href="#-avsc"></a>

#### -layout -- File of gendb.msg and gendb.msgfield rows: the layouts of app messages
<a href="#-layout"></a>

#### -env -- Cluster an address -gw reaches; picks the stored token
<a href="#-env"></a>
