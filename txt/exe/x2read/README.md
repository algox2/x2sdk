## x2read - X2 - Read client


### Syntax
<a href="#syntax"></a>
```usage
x2read: X2 - Read client
Usage: x2read [[-stream:]<string>] [options]
    OPTION           TYPE    DFLT      COMMENT
    -in              string  "data"    Input directory or filename, - for stdin
    -proc            string  ""        How this process attaches: <proc_id>, or a key:value list
    -gw              string  "random"  Comma-separated gateways, and a policy that chooses among them
    [stream]...      string            Streams to read: name, name@range, a key address, or what -watch names
    -tlsconf         string  ""        TLS configuration to use
    -format          enum    human     Output format (ssim|bin|trafmsg|none|human|cut|otlp)
    -inc             string  ""        Print only messages whose printed text contains a match of this regx
    -conn_timeout    double  10.0      Connect timeout, sec (0 - system-defined)
    -conn_backoff    double  10.0      Least time between two dials of one gateway, sec (0-immediate)
    -conn_max_retry  int     6         Passes over the gateway set per outage; 0 tries each gateway once, then exits
    -progress        double  0.0       Print periodic progress reports at this interval, sec (0 - disable)
    -token           string  ""        Present this token outright, instead of finding one for -user
    -user            string  ""        Authenticate as this principal, using a stored token
    -r                                 Authenticate as root; shorthand for -user:root
    -q                                 Quiet mode (don't print 'connected', 'disconnected' etc)
    -acklevel        int     1         Ack level for reading
    -hdronly                           Subscribe to record headers only: the gateway sends no payload bodies
    -inorder                           Deliver all streams in one merged order, ranked by (sequencing time, partition)
    -parent                            Read the streams through their partitions; positions are the partition's
    -report                            Print final report & stats
    -fsid            string  ""        Expected FSID
    -test_badmsg                       (test only) write a bad message on the request lane and on the prmon ring
    -test_sig        string  ""        (test only) override X2 protocol signature
    -test_refetch    int     0         (test only) re-send each range fetch N extra times, same request id
    -rate            int     1000      Most reports a second on each watch
    -hb                      Y         Ask for heartbeats and an idle deadline; -hb:N: none
    -hbtimeout       int     0         Idle-drop deadline sec to ask for with -hb; 0 = framing default
    -boost           int     0         With -watch:metric, sample each watched metric this many times faster
    -schema          enum    none      Load the payload schemas avro records name: none, lazy, or preload a snapshot (none|lazy|preload)
    -field           string  ""        Print this field of each message, by dotted path, in place of the message
    -flush                             Flush the metric's pending bars before a key history read of /sys/metric
    -hdr                               Show committed message header with timestamp
    -watch           enum              Watch instead of read: stream a fact about each path, or metric (eof|member|ssim|metric)
    -test_repost     int     0         (test only) post each range fetch again at its head after N messages
    -test_placed     int     -1        (test only) post the first begin of a direct read placed, at txn index N
    -bars                              Print metric blocks bar by bar, each value in decimal
    -term                              Escape control bytes of remote text even when output is not a tty
    -test_race       string  ""        (test only) MODE:STREAM_ID: race the txn on the native-api request lane
    -test_prmon      string  ""        (test only) def|pub: write a slot-reuse metric on the prmon ring
    -verbose         flag              Verbosity level (0..255); alias -v; cumulative
    -debug           flag              Debug level (0..255); alias -d; cumulative
    -trace           string  ""        Trace expression: log categories to enable, as category[:filter],...
    -help                              Print help and exit; alias -h
    -version                           Print version and exit
    -signature                         Show signatures and exit; alias -sig
```

### Message Range Syntax
<a href="#message-range-syntax"></a>

Attach an `@<range>` suffix to the stream name.  The separator is `..`
(two dots).

| Syntax                   | Meaning |
| ------------------------ | ------- |
| `x2read stream@N`        | single message at seq N |
| `x2read stream@A..B`     | half-open range `[A, B)` |
| `x2read stream@A..`      | from A onward, tail forever |
| `x2read stream@A..eof`   | from A to current eof (snapshot) |
| `x2read stream@A..inf`   | synonym for `A..` |
| `x2read stream@eof..`    | from eof onward, tail -f |
| `x2read stream@-N..eof`  | last N messages |
| `x2read stream@-20..-10` | window `[eof-20, eof-10)` |
| `x2read stream@A..eof+N` | from A, follow past eof for N more |
| `x2read stream@..N`      | `[0, N)` |
| `x2read stream@..`       | `[0, inf)` — whole stream, follow |
| `x2read stream`          | `[0, inf)` — whole stream, follow (same as `@..`) |
| `x2read entry`           | the one message the entry's address names |
| `x2read entry/`          | from the position the cut names, follow |

A `<seq>` endpoint is one of:

* an integer, e.g. `100`
* `eof` — the stream's eof at the time of the open ack
* `inf` — infinity sentinel (valid only as the upper bound)
* `-N` — shorthand for `eof-N`
* `<sym>+N` / `<sym>-N` — a single offset applied to `eof` or an
  absolute integer.  At most one `+` or `-` per endpoint;
  `eof+10-5` is rejected.

An integer is decimal digits alone, so `1x`, `0x10`, `+5` and `1..2..3` are
rejected.  An absolute integer reaches 2^63-1, and an offset the range of a
32-bit integer, so `eof-2147483648` is accepted and `eof+2147483648` rejected.

Resolution clamps any sub-zero result to 0, and a sum past 2^63-1 to 2^63-1.

A range that states no left endpoint — a bare stream name, `@..`, or
`@..N` — begins wherever the open says to begin.  An ordinary open says
nothing about a position, so the answer is zero and such a read starts
at the beginning of the stream and follows forever.  A reference open
answers a position per stream, which is the next section.

### Positions Retention Freed
<a href="#positions-retention-freed"></a>

A range that starts below the stream's retention floor gets a gap where the freed
records would be, then the records after it, so the output still accounts for
every position asked for.  A range the gap covers whole ends with the gap.  A
record whose key the reader may not read prints as a gap at its position too.
Here `/public/gp` is a stream whose first 8980 records retention has freed:

```
$ x2read '/public/gp@0..eof' -format:ssim
x2.GapMsg  request_id:-0-0.2  stream_id:1.6  beg:0  end:8980
x2.TrafMsg  stream_id:1.6  src:x2bench-555-1  seq_x2traf:8980  ...
```

To keep a range readable, cut it before it is written; retention frees nothing at
or above a cut.

### Reading An Entry That Names A Position
<a href="#reading-an-entry-that-names-a-position"></a>

Some path entries hold an address rather than a path — `path /cut/audit
-create -linkto:/public/orders@1000` records one, and so does every cut
reference.  Such an entry is a bookmark, and naming it reads the one
message it bookmarks, because an address with no `..` after it is a single
message everywhere the range grammar accepts one:

```bash
x2read /cut/audit                       # the message at /public/orders@1000
x2read '/public/orders@1000'            # the same message, named directly
x2read '/public/orders@1000..'          # a window from it, which the entry does not name
```

The range grammar applies to a stream name, so a window starting at a
bookmark is asked for by naming the stream and the position, or with the
trailing slash below.

### Reference Open
<a href="#reference-open"></a>

A name ending in `/` is a reference: it asks for what the entry *holds*
rather than for the entry itself, which for a link is a different thing
and for a directory is the same one.  When the entry holds a bookmark,
what it holds is what that message names rather than the message.  When that message is
a cut, the open expands into one stream per component and answers each
with the position the cut named for it, so the read resumes where the
consumer that sealed the cut had got to.  Here `/cut/abc` is a cut entry, such
as the one a checkpointing program keeps at the path its `-cut` names, or the
`/group/<id>/cut` that a Kafka consumer group commits to:

```bash
x2read '/cut/abc/'                    # every stream the cut names, from the cut
x2read '/cut/abc/@..eof'              # the same, stopping at each stream's current end
```

The slash and the range compose: the cut supplies the left endpoint and
the range may still bound the right one, which is what makes the second
form terminate instead of following forever.  A range that states its own
left endpoint overrides the cut for that read — `x2read '/cut/abc/@0..'`
re-reads from the beginning — since a stated position is the reader's own
decision.

The whole open is refused, rather than partially answered, when any
component names a stream this gateway does not serve, one the caller may
not read, or a position below what the stream's holders still retain.  A
resume that began with a subset of its inputs would read into a state that
accounts for nothing, so a refusal is the only safe answer.  The refusal
arrives as an error naming the reason — `History gone` for the retention
case — and no stream of the cut is opened.
Quote the argument in the shell: a trailing slash survives unquoted, but
the paths it appears in often contain characters that do not.

### Key Addresses
<a href="#key-addresses"></a>

A stream that holds key-value records has a keyed index, and a bracket after the
path addresses that index by key.  Each record answered is the whole stored
record, the same message a sequence read of it returns, so `-hdr` shows the
committed message header as it does for a sequenced read.

| Syntax                             | Meaning |
| ---------------------------------- | ------- |
| `x2read 's[mykey]'`                | the value stored under key `mykey` |
| `x2read 's[user/%]'`               | every key that starts with `user/`, in key order |
| `x2read 's[]'`                     | every key, the same as `s[%]` |
| `x2read 's[a]..[b]'`               | every key from `a` up to `b`, `b` excluded, in key order |
| `x2read 's[a]..'`                  | every key from `a` on |
| `x2read 's[]..'`                   | every key |
| `x2read 's:kv[mykey]'`             | key `mykey` of the keyed index, named `kv` here |
| `x2read 's[50%25]'`                | the key `50%`: `%` and two hex digits stand for one byte |
| `x2read 'a[k1]' 'b[k2]'`           | key `k1` from stream `a`, key `k2` from stream `b` |
| `x2read 's[k1]' 's[k2]'`           | keys `k1` and `k2` from stream `s` |
| `x2read 's[a]@'`                   | every value key `a` held, oldest first, its deletes included |
| `x2read 's[a]@..'`                 | the newest value of `a`, then each new one as it lands |
| `x2read 's[user/%]@..'`            | the same for every key that starts with `user/` |
| `x2read 's[a]@-10..'`              | the last ten values of `a` |
| `x2read 's[a]@3..5'`               | values 3 and 4 of `a`, counting from 0 |
| `x2read 's[a]@eof-1'`              | the newest value of `a` |
| `x2read '/fraud/tx:card[5]..[9]'`  | ids 5 through 8 of the declared index `card` |
| `x2read 'd[a]@'`                   | every value of `a` on each stream directly in directory `d`, stream by stream |
| `x2read 'd/%%[a]@'`                | the same on each stream below `d`, at any depth |
| `x2read '/fraud/tx:card[7]'`       | id 7 of the declared index `card` |
| `x2read '/fraud/tx:card[7]@-10..'` | the last ten records of id 7, on an index declared `-history` |

A bracket holds one key, and a `%` at its end turns it into a prefix that
names every key starting with what stands before the `%`.  An empty bracket is
the prefix of every key, and around `..` it is an open bound.  Keys sort in
byte order, so `user/10` comes before `user/9`.  A key runs to the first `]`,
so it may hold `..`, `@`, `:` or spaces, and the whole argument wants quoting in
the shell.  Write a `]`, a `%` or any other byte as `%` and two hex digits:
`%5D`, `%25`.  The index name after `:` is optional for the stream's keyed
index, which a stream has at most one of.  A key address takes no position
range, and no `-parent`, which `x2read.parent_key` refuses.  x2read reads a key
address through lib_x2cli's read, as x2cli, pyx2 and napix2 do: the plain keys
of one stream ride one read, which asks them in key queries of up to 4096 keys
and 64KB, and a key that stands nowhere prints
`x2read.error key:<key>  comment:"Record not found"`.  A key read the library
fails itself, such as an address whose stream another argument reads, prints
`x2read.error  addr:<address>  comment:<reason>` and exits 1.

`@` after one key reads that key's history, the values in the order the stream
wrote them, on an index declared `-history`; any other index refuses the read.
`@` after an id of a dense index declared `-history` reads that id's records the
same way.  The positions count the key's own values, or the id's own records,
and the history keeps every value still in the stream's retention window.
x2read refuses a window whose end depends on the key's count, such as `@eof-2`
or `@..-1`, with `x2read.bad_range`.

`@..` after the key part follows the keys instead.  The read prints each key's
newest record and then each newer record as it lands, the delete of a key
included, and runs until it is interrupted, as a read of a stream with no range
does.  Two values that one key takes in quick succession may arrive as the
later one alone.  A prefix takes `@..` and no other window, and any index that
keeps one value per key can be followed.  The gateway judges the follow at the
key address of the key or prefix, and each record at its own key, so a reader
granted the keys under `orders:` follows those keys and no others.

A window of two UTC times, each as `2026-11-05T18:00:00Z` or empty for open,
reads the values whose time meets it, and may also answer the value just before:
`x2read 's[a]@2026-11-05T18:00:00Z..2026-11-05T19:00:00Z'` reads the values of
`a` in that hour.
This holds for a history in time order: a value written after a later one may
be missed.  A resolution may also answer earlier blocks that it has not rolled
up yet.  A metric block's time is its first bar's, any other value's when it
was sequenced.

A key range is read in pages of at most 256 keys.  A full page ends with the key
that the next page resumes at, and x2read asks for the next page until the range
ends.

A key that is not present prints `x2read.error  ...  comment:"Record not found"`.
A stream is opened once per invocation however many keys name it, and the keys
ride one batched query, so a thousand keys cost one connection.  A key repeated
on the same stream is answered once.

`:<index>` after the path names an index declared over the stream
([index.md](/txt/protocol/x2cmd/index.md)).  Its keys are the ids, written in
decimal, and each id answers its newest record, cut to the newest message that
carries the id.

`@` addresses a stream by position and a bracket addresses it by key, so
`stream@5` reads *sequence* 5, while `stream[5]` reads the value stored under
the *key* `5`.

### Reading Keyed Rows
<a href="#reading-keyed-rows"></a>

A stream that carries ssim rows keys each row `<ssimfile>:<pkey>`, where the
pkey is the first attribute of the tuple.  `/sys/cmd` carries the cluster's own
tables this way, and so does any keyed stream an application writes ssim rows
to.  A key address reads the rows ([Key Addresses](#key-addresses)): a prefix
reads the rows under it as they stand, and `@..` after it follows them.  A row
prints as `report.x2read_ssim` carrying the tuple, the seq of the record that
wrote it, and the verb the record carries: `insert` or `replace` for a row
written whole, `update` for a change of the attributes it names, `del` for a
row taken off.  Most changed rows of `/sys/cmd` are `replace`, since the office
writes every row it merges whole.

A row read is a read of a key address other than one plain key, `name[key]`,
or a read of a partition the command line names.  A `-parent` read names streams,
so a record of it that carries no row prints as a read of its stream does.  A record of a row read that carries no ssim row, such
as a `key:value` record, prints as one `report.x2read_record` line carrying its
seq, its stream, the path the read opened the stream by, and the text a plain
read prints, quoted.  A key address on a directory reads each stream in it in
turn, so the path names the stream, the sender of an OTLP route, each record
came from; a read that reaches a stream through its partition (`-parent`)
prints an empty path.  Every stream the address reaches needs a keyed index:
one without refuses the read, and a keyed directory (`index <dir>:kv -create`)
keys each stream below it.  So each line of a row
read is one tuple, and the bytes a writer chose never start a line of their own:
a record whose text holds a newline and a `report.x2read_ssim` tuple prints as
one quoted value.  A read of plain keys prints each record as a plain read does.
`-hdr`, `-field`, `-digits` and a `-format` other than `human` print the record
as they print any record.

```bash
x2read -r -q '/sys/cmd[x2db.path:/public/%]'    # the paths under a directory, once
x2read -r -q '/sys/cmd[x2db.x2node:%]@..'       # every node, then each change
x2read -r -q '/public/kv[%]@..'                 # every row of a keyed stream, then each new one
```

Pipe the report through `ssimfilt` to get the tuples themselves:

```bash
x2read -r -q '/sys/cmd[x2db.x2node:%]' | ssimfilt report.x2read_ssim -field:data -format:field
```

A prefix is any leading part of the key:

| Address                         | Rows |
| ------------------------------- | ---- |
| `/sys/cmd[x2db.x2node:%]`       | every node |
| `/sys/cmd[x2db.session:%]`      | every client session |
| `/sys/cmd[x2db.path:/public/%]` | the paths directly under `/public` and below it |
| `/sys/cmd[x2db.path:/public%]`  | the same, plus the `/public` row itself |
| `/sys/cmd[x2db.path:/%]`        | every path |
| `/sys/cmd[x2db.%]`              | every table whose name starts with `x2db.` |

A row of `/sys/cmd` is always whole, so a reader keeps the newest row per key.

#### Who may read what
<a href="#who-may-read-what"></a>

A key address carries its own ACL, so a principal may hold a stream's rows
without holding the stream.  The walk that decides a path continues past the
stream through the rules on its key addresses, shortest prefix first, so
`/sys/cmd[]` speaks for every row of the command stream and
`/sys/cmd[x2db.token:]` overrides it for that table.  The shipped rules read:

| Address                    | Rule |
| -------------------------- | ---- |
| `/sys/cmd`                 | `all -r`: the log is root's, so the records themselves are not readable |
| `/sys/cmd[]`               | `all +r`: every table is |
| `/sys/cmd[x2db.token:]`    | `all -r`: except the ones that carry a proof of identity |
| `/sys/cmd[x2db.session:]`  | `all -r`, `ui +r`: and the ones that say who is signed in |
| `/sys/cmd[x2db.user:]`     | `all -r`, `ui +r`: and the user rows, which say who is root and enabled |
| `/sys/cmd[x2db.userrole:]` | `all -r`: and who holds a role |
| `/sys/cmd[x2db.userproc:]` | `all -r`: and the userproc definitions, which carry a command line |

So an ordinary user reads `x2db.x2node:` or `x2db.path:` and is refused
`x2db.token:`, and none of that lets them read `/sys/cmd` itself.  Grant or
narrow a prefix with the same verb that sets any other rule, naming the
address:

```bash
echo "acl '/sys/cmd[x2db.token:]' -addperm:auditor:+r" | x2cli -r
echo "acl '/public/kv[orders:]' -addperm:alice:+r" | x2cli -r
```

A row of the path or link table is the tree's own entry, so it takes one test
more: the principal must also see the path the row is about.  Alice following
`/sys/cmd[x2db.path:/home/%]@..` receives `/home/alice` and the streams root
creates there, and nothing of `/home/bob`.  Every other table is all or nothing
at its address.

The same rules decide each key: `x2read 'stream[k]'` answers with the record
when the caller holds `k`, and answers as it does for a key that is not there
when it does not, so nothing about the key space leaks.  A position range
serves whole records with no named key, so it is judged at the stream itself.  A
key range is judged at the key address of the longest prefix its two keys share,
and each record of the answer is judged at its own key
([acl.md](/txt/x2/acl.md)).

#### Waiting for a write to be committed
<a href="#waiting-for-a-write-to-be-committed"></a>

A record is answerable by key once the cluster has committed it.  A bounded eof
watch is where the cluster states that, and it is the wait to use before
reading back what was just written:

```bash
x2read -r -q -watch:eof -acklevel:1 '/public/kv@..eof'
report.x2read_eof  stream:/public/kv  acklevel:1  eof:5  eof_level:5  part_eof:91330  part_eof_level:91330
```

`eof` is the stream's end and `eof_level` is how far the stream is held on
`-acklevel` distinct nodes, so the two meeting at the position the writer
reached is the commit.  A script tests that `eof_level` has passed the position
it wrote to, since the state before the write also has the two equal.

Polling the records instead, reading until the expected text appears, waits for
the same event through its consequence and cannot tell a read that is early
from one that is wrong: both answer with nothing, and the wrong one answers
with nothing until the script gives up.

### Choosing a gateway
<a href="#choosing-a-gateway"></a>

`-gw` is a comma-separated list, and each element is either a gateway or a
policy.  A gateway is written `host:port`, a node index `N`, one gateway proc
`N-P`, or a gateway's unix socket path, and several joined by `|` are one
element: `1-1|2|3-1` is x2gw-1-1, every gateway on node 2, and x2gw-3-1.  The
gateways named are the set x2read may use; naming none means every gateway of
the local instance.

Under the default policy `random` the read starts at a random gateway, so many
readers given the same list spread over the gateways, and a gateway that
refuses the connection is skipped for the next one in the list.  `first` dials
them in the order given, which a test that wants the same gateway every run
passes.  `lb` starts at a random gateway and then moves once to the one the
cluster judges best for the read: the least loaded gateway close to the stream's
partition, unless its load exceeds the least loaded gateway's by more than the
topology's `gwmoverate`.  `home` places each stream on a gateway close to its
partition, whatever the gateways' loads; with `-inorder`, which merges the
streams on one session, `home` reads as `lb`.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

The value is a comma-separated list of key:value tokens, in which a bare token
is the proc id.  The keys are `id`, `prefix`, `in`, `out`, `nick`, `gw` and
`shadow`.  x2sup sets the option when it runs x2read as a native-api
userproc.

#### -gw -- Comma-separated gateways, and a policy that chooses among them
<a href="#-gw"></a>

#### -stream -- Streams to read: name, name@range, a key address, or what -watch names
<a href="#-stream"></a>

#### -tlsconf -- TLS configuration to use
<a href="#-tlsconf"></a>

#### -format -- Output format
<a href="#-format"></a>

With -format:human (the default), output is printed as ssim tuples decoded and indented for reading on a terminal.
With -format:ssim, the same tuples are printed compact (one per line), terminal-safe and fully quoted for machine parsing.
With -format:bin, data is printed as binary: whole X2 messages back to back, which `x2dump` and other tools that read native X2 messages accept.
Each record is its committed x2.Txnmsg with `-hdr`, and each message it carries without it.
The bytes are another party's and no escape may change them, so x2read refuses
-format:bin and -format:trafmsg, which writes TrafMsg records raw too, when standard output
is a terminal (x2read.bin_tty): pipe it or redirect it to a file.
With -format:otlp, each message of x2gw's OTLP route prints as one line of the OTLP JSON
export it holds (txt/x2/otlp.md), keyed by its trace id or not, the form an OpenTelemetry
Collector's file receiver and `jq` read.  So does each record a Collector's `kafka` exporter
writes to a topic `/topic/<name>`, protobuf or OTLP JSON, whose name gives the signal:
`otlp_spans`, `otlp_logs`, `otlp_metrics`, or one of them under a user, as `alice.otlp_spans`.
Read the topic by that path or a `part-N` stream below it: the stream read by another name (a
link's target, or its partition with -parent) has no signal, and its Kafka records print
`x2read.not_otlp`.  A message of another kind prints `x2read.not_otlp`
with its stream's path and position to standard error, so standard output holds only OTLP
JSON, and x2read goes on and exits 1:

```bash
x2read -r -q '/lf/ingest/acme[4bf92f3577b34da6a3ce929d0e0e4736]@' -format:otlp
```

#### -inc -- Print only messages whose printed text contains a match of this regx
<a href="#-inc"></a>

The filter is applied to the complete printed text of each message --
the header shown by `-hdr` plus the payload, across all of
its lines -- so a message can be selected by anything visible in the
output: a message type, a header field like `seq:`, or payload content.
The expression is an SQL-style regx (`%` matches any run of characters,
`_` any one, `\d`, `\w` and `\s` a digit, word or space character, `\` before
any other character makes it literal) matched anywhere in the text, and one
that does not compile ends x2read with `x2read.bad_inc`.  A message that does not match is skipped
entirely; matching messages print exactly as they would without the
filter.  Under `-format:bin` the regx matches the message bytes, so it
selects by payload text; a metric feed is never filtered.

```bash
x2read -r /orders -inc:x2.KeyedMsg -hdr         # only keyed records
x2read -r '/orders@0..eof' -inc:buy            # select by payload content
```

#### -conn_timeout -- Connect timeout, sec (0 - system-defined)
<a href="#-conn_timeout"></a>

#### -conn_backoff -- Least time between two dials of one gateway, sec (0-immediate)
<a href="#-conn_backoff"></a>

#### -conn_max_retry -- Passes over the gateway set per outage; 0 tries each gateway once, then exits
<a href="#-conn_max_retry"></a>

#### -progress -- Print periodic progress reports at this interval, sec (0 - disable)
<a href="#-progress"></a>

#### -token -- Present this token outright, instead of finding one for -user
<a href="#-token"></a>

#### -user -- Authenticate as this principal, using a stored token
<a href="#-user"></a>

#### -r -- Authenticate as root; shorthand for -user:root
<a href="#-r"></a>

#### -q -- Quiet mode (don't print 'connected', 'disconnected' etc)
<a href="#-q"></a>

#### -acklevel -- Ack level for reading
<a href="#-acklevel"></a>

#### -hdronly -- Subscribe to record headers only: the gateway sends no payload bodies
<a href="#-hdronly"></a>

The read asks the cluster for each record's coordinates and not its contents,
so the payload never travels.  What arrives is the committed message header —
the stream ids, the three positions, the source node, the epoch and both
timestamps — followed by the payload's own type, with no bytes of the payload
itself.

This is a different thing from printing less.  `-trace:payload_lim:N` shortens
what a record's payload looks like on screen once the whole record has been
received and paid for; `-hdronly` means the bytes were never sent.  The saving shows up
in the `-report` totals as a smaller `tot_bytes` against an unchanged
`tot_msgs`, and in delivery rate, since a reader's byte credit buys headers
instead of bodies and one response window carries far more records.

Use it to answer questions about a stream's shape rather than its content: how
fast it is being written, what message types it carries, when each record was
sequenced, where a gap sits.  `-hdronly` turns `-hdr` on, since the header is
the whole of what arrives.

```bash
x2read -r -hdronly /public/orders            # coordinates of every record, tailing
x2read -r -hdronly -report:Y '/public/orders@0..eof'
```

#### -inorder -- Deliver all streams in one merged order, ranked by (sequencing time, partition)
<a href="#-inorder"></a>

#### -parent -- Read the streams through their partitions; positions are the partition's
<a href="#-parent"></a>

#### -report -- Print final report & stats
<a href="#-report"></a>

#### -fsid -- Expected FSID
<a href="#-fsid"></a>

#### -test_badmsg -- (test only) write a bad message on the request lane and on the prmon ring
<a href="#-test_badmsg"></a>

A native-api userproc's forged messages, for the x2test `userproclane`.  Before its
first direct read, x2read writes a metric sample on its first request lane, which the
txn drops and counts (`n_userproc_badmsg`), and defines on its `prmon` ring the
status metric `<owner>.proc.vmrss_bytes` that x2mon samples for it, which x2mon
drops and counts (`n_userproc_badmsg`).

#### -test_sig -- (test only) override X2 protocol signature
<a href="#-test_sig"></a>

#### -test_refetch -- (test only) re-send each range fetch N extra times, same request id
<a href="#-test_refetch"></a>

#### -rate -- Most reports a second on each watch
<a href="#-rate"></a>

#### -hb -- Ask for heartbeats and an idle deadline; -hb:N: none
<a href="#-hb"></a>

#### -hbtimeout -- Idle-drop deadline sec to ask for with -hb; 0 = framing default
<a href="#-hbtimeout"></a>

#### -boost -- With -watch:metric, sample each watched metric this many times faster
<a href="#-boost"></a>

x2read asks the producer of each subscribed metric to sample it faster.  It
renews the ask for as long as the read lasts.  Only a metric that its producer
marks boostable takes the boost.

#### -schema -- Load the payload schemas avro records name: none, lazy, or preload a snapshot
<a href="#-schema"></a>

With `lazy`, x2read asks `/sys/schema` for each schema id the first time a
record names it, and holds that stream's records until the answer comes.
`preload` also reads all of `/sys/schema` at login.  An id `/sys/schema` does
not hold prints `x2read.schema_unknown`, and its records read with every field
absent.  [msgschema.md](/txt/x2/msgschema.md) has the detail.

#### -field -- Print this field of each message, by dotted path, in place of the message
<a href="#-field"></a>

Each message prints as one `lib_x2cli.Fieldval` line: the value and its kind, or
`absent` and the reason.  A path names object members, record fields, map keys
and array indexes; `@key` reads a keyed record's key and `@<name>` a header.
`/public/fills` is the stream of [Adding a schema](/txt/x2sdk/guides/schema.md):

```bash
x2read -schema:lazy -field:qty '/public/fills@0..eof'
x2read -field:@key '/public/imdb@0..eof'
```

#### -flush -- Flush the metric's pending bars before a key history read of /sys/metric
<a href="#-flush"></a>

`/sys/metric` exists only on a cluster whose topology sets `metrichist:Y`.  A
local instance started with `x2sup -temp -daemon -topo_opts:metrichist:Y,npart:3`
has it.  x2read first asks the cluster to publish the bars that the stream does
not hold yet.  The read then answers with those bars in it.  When the cluster
refuses the flush, the read answers what the stream already holds.

#### -hdr -- Show committed message header with timestamp
<a href="#-hdr"></a>

#### -watch -- Watch instead of read: stream a fact about each path, or metric
<a href="#-watch"></a>

Streams a fact the gateway already holds about what each arg names, and opens
nothing: no record is read and none is printed.  An eof or member watch names
paths, and a metric watch metric patterns.  For an
eof or member watch the gateway first echoes each stream the watch covers, one
line with its path and id, then the reports follow.  With `eof` each report is
where a stream got to:

```bash
x2read -r -watch:eof /public/orders
report.x2read_watch  stream:/public/orders  stream_id:0.7  gone:N
report.x2read_eof  stream:/public/orders  acklevel:1  eof:4021  eof_level:4021  part_eof:91330  part_eof_level:91330
```

`eof` is the live edge of the stream and `eof_level` is how far the stream is
held on `-acklevel` distinct nodes.  The difference between them is the commit
lag.  Run it at `-acklevel:2` on a multi-node
cluster to watch that lag directly:

```bash
x2read -r -watch:eof -acklevel:2 /public/orders    # eof runs ahead of eof_level
```

The `part_` pair is the same two positions for the partition hosting the
stream, which is the axis retention and partition progress are measured on.

A path names a stream, or a directory, which means the streams directly in
it, so `-watch:eof /public` follows every stream in `/public`, the ones created
there after the watch was made included, and none in a directory below.  A
watch has no end of its own, so the run tails until interrupted, like
`-hdronly` on an unbounded range.  The range grammar bounds it: `@..eof` after
the path ends the read once the gateway has reported the state as it stands,
and no range, or `@..`, keeps watching.

```bash
x2read -r -watch:eof '/public/orders@..eof'    # the eof once, then exit
```

`-watch:member` reports who holds each stream in which role and where each has
got: the member table under each path as it stands, then each member's
heartbeat as it lands, and a member's row going with `gone:Y`.  Each
`report.x2read_member` row names the stream, the member's proc and role, its
positions, `size_bytes` and `load`:

```bash
x2read -r -watch:member /public/orders
```

The rows of a keyed stream are read and followed by key rather than watched
([Reading Keyed Rows](#reading-keyed-rows)), and `-watch:ssim` is refused with
`x2read.bad_watch`.

`-watch:metric` watches metrics.  Each arg is a pattern of metric names, and
several args watch every metric any of them matches.  With no arg the watch
covers every metric.  The feed covers every node of the `-gw` set, and naming
no gateway makes the set the whole cluster.  A gateway serves only the metrics
of its own node, so x2read holds one session on one gateway per node and prints
the feeds merged.  Narrow the set to read fewer nodes.  A node that goes down
rejoins the feed when it comes back.

```bash
x2read -r -watch:metric -rate:100                          # every metric of every node
x2read -r -watch:metric '%.proc.%' -gw:2                    # node 2 only
x2read -r -watch:metric '%.vm_bytes' '%.cpu_hz' -gw:'1|3'   # two patterns, nodes 1 and 3
```

To record a long run compactly, save the feed with `-format:bin` and print it
later with `x2dump`.  The saved file holds each metric's definition, and then
its updates in the batches the gateway sent.  `x2dump` prints them as the lines
x2read prints live.

```bash
x2read -r -watch:metric -format:bin > metrics.bin
x2dump metrics.bin
```

`-rate` is the session's watch rate, told to the gateway once when the
connection authenticates: a report goes out when the fact moved, at most
`-rate` a second on each watch, each carrying the latest state.

This is how a producer checks its own writes are durable without reading them
back.  Publish with `x2write`, watch with `x2read -watch:eof -acklevel:2` on
the same stream, and the reported `eof_level` is the position below which
every record survives a single node loss.

#### -test_repost -- (test only) post each range fetch again at its head after N messages
<a href="#-test_repost"></a>

#### -test_placed -- (test only) post the first begin of a direct read placed, at txn index N
<a href="#-test_placed"></a>

#### -bars -- Print metric blocks bar by bar, each value in decimal
<a href="#-bars"></a>
Each bar of an `x2.MetricBlockMsg` prints as an `x2read.Bar` row, its start in
UTC and each value a decimal of the digits its block says.  Other messages
print nothing.

```bash
x2read -bars '/public/tsdb/bar-1s:1m[gb.freq]@-1..'
```

#### -term -- Escape control bytes of remote text even when output is not a tty
<a href="#-term"></a>

#### -test_race -- (test only) MODE:STREAM_ID: race the txn on the native-api request lane
<a href="#-test_race"></a>

A native-api userproc's attack on its own request lane, for the x2tests
`userprocforge` and `userprocrace`.  Before its first direct read, x2read forks a
toggler that shares the lane toward the txn of STREAM_ID and rewrites the newest
message as fast as it can, then posts 20000 messages (2000 for `request`) one at a
time, each after the txn has read the one before:

| MODE      | posts                               | the toggler flips |
| --------- | ----------------------------------- | ----------------- |
| `pub`     | a PubMsg of one record to STREAM_ID | the type, to a read request's |
| `member`  | a read request for STREAM_ID        | member_id.proc_id, to a gateway's |
| `request` | a read request for STREAM_ID        | request_id.value, to the previous request's |

No request ends.  A txn that judges the message in the ring slot admits a forged
publish or read, or exits on a duplicate cursor id; one that judges its own copy
drops or parks each.

#### -test_prmon -- (test only) def|pub: write a slot-reuse metric on the prmon ring
<a href="#-test_prmon"></a>

A native-api userproc's metric messages, for step `metric.func/userprocslotmetric`.  At
startup x2read writes on its `prmon` ring, under metric index 0xfffffff1 of its proc id:
`def` defines the gauge `<owner>.slottest` and samples it at 1; `pub` samples the same
id at 777 with no definition, then writes the status definition that x2mon refuses.  A
userproc that takes over the slot of one that ran `def` shares its proc id, so its
`pub` names the earlier holder's metric, which x2mon has dropped by then.
