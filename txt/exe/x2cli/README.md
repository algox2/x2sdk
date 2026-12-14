## x2cli - X2 command-line client


### Syntax
<a href="#syntax"></a>
```usage
x2cli: X2 command-line client
Usage: x2cli [options]
    OPTION           TYPE    DFLT      COMMENT
    -in              string  "data"    Input directory or filename, - for stdin
    -gw              string  "random"  Gateways to dial and a policy (first, random, lb, home), comma-separated
    -conn_timeout    double  10.0      Connect timeout, sec (0 - system-defined)
    -conn_backoff    double  10.0      Least time between two dials of one gateway, sec (0-immediate)
    -conn_max_retry  int     6         Passes over the gateway set per outage; 0 tries each gateway once, then exits
    -tlsconf         string  ""        TLS configuration to use
    -async                             Do not wait for response after sending command
    -echo                              Echo commands to stdout
    -showlog                           Show the node logs /sys/log-%, which root and the role admin read
    -showsrc                           Show which process sent the message
    -at              string  ""        Prefix for subsequent commands
    -user            string  ""        Authenticate as this principal, using a stored token
    -env             string  ""        Cluster an address -gw reaches; picks the stored token
    -r                                 Authenticate as root; shorthand for -user:root
    -e                                 Stop at the first command that fails, the way sh -e does
    -u                                 (Troubleshooting) use unreliable messaging for commands
    -token           string  ""        Present this token outright, instead of finding one for -user
    -hb                      Y         Ask for heartbeats and an idle deadline; -hb:N: none
    -hbtimeout       int     0         Idle-drop deadline sec to ask for with -hb; 0 = framing default
    -ssim                              Print every reply as raw ssim tuples, as -ssim does for one command
    -color           enum    auto      When a table carries color (auto|always|never)
    -cluster                           Print the cluster name from the gateway hello, then exit
    -term                              Escape control bytes of remote text even when output is not a tty
    -verbose         flag              Verbosity level (0..255); alias -v; cumulative
    -debug           flag              Debug level (0..255); alias -d; cumulative
    -trace           string  ""        Trace expression: log categories to enable, as category[:filter],...
    -help                              Print help and exit; alias -h
    -version                           Print version and exit
    -signature                         Show signatures and exit; alias -sig
```

### Where each verb is documented
<a href="#where-each-verb-is-documented"></a>

Every verb this client forwards has a page of its own under
[x2cmd](/txt/protocol/x2cmd/README.md): its syntax, what it is for, output a
comptest captured from a running cluster, and the REST endpoint that reaches the
same command over HTTP.  This page is about the client -- how a line is typed,
completed and rendered -- and the verbs themselves are there.

### The verb's filter is its first argument
<a href="#the-verb-s-filter-is-its-first-argument"></a>

Most verbs take a filter — a pattern selecting which rows they act on.
`session dev1.x2gw-0-0@1 -del` ends one session; `conn %user-0-0% -kill`
drops one connection; `userproc notif -del` forgets one child.  The filter is
positional, and its position is fixed: it is the **first** argument after the
verb.

That the position is fixed rather than merely conventional is worth stating,
because a verb's flags may also take values.  In `session -update -notifystream
/public/anon` the word `/public/anon` is the value of `-notifystream`, not a
filter, and the verb acts on the caller's own session because no filter was
given.  Writing the filter after a flag does not reach the rows it names:
`session -update -notifystream /public/anon dev1.x2gw-0-0@1` sets the caller's own
session, not `@1`.

So write the filter first, and give a flag its value with either spelling —
`-update -notifystream:/public/anon` or `-update -notifystream /public/anon` are the same thing.
A filter left out means the verb's own default, which for the session verbs
is the caller's own session.

### The read verb
<a href="#the-read-verb"></a>

Most lines a user types are forwarded to the gateway as commands.  The
`read` verb is the exception: it runs on the client itself (it is
registered `at:x2cli-0-0`) and uses x2cli's own connection, via
`lib_x2cli`, to open a stream for reading and fetch a message range —
the same protocol path `x2read` takes, without spawning a separate
process.

```bash
read <stream@msgrange> [-q] [-bg] [-inc:<regx>]
read <stream[key]> [-q] [-inc:<regx>]
read <pattern> -stop
```

`<stream@msgrange>` uses the same `@`-range grammar as `x2read` (e.g.
`/public/anon@5`, `/public/anon@0..eof`, `/public/anon@-10..`); the
name may be a wildcard, in which case each matched stream is fetched in
turn.  A key address reads by key, with the same bracket grammar as
`x2read`:

```bash
read '/public/kv[a]'           # one key
read '/public/kv[a]..[m]'      # the keys from a up to m, in key order
read '/public/kv[]..'          # every key
read '/public/kv[a]@-10..'     # the last ten values of a, at an index declared -history
read '/public/kv[a]@2026-11-05T18:00:00Z..'  # the values of a from that time on
read '/public/kv[a]@..'        # follow a: its newest value, then each new one
read '/public/users:all[5]'    # id 5 of the declared index all
```

lib_x2cli reads a key address for x2cli as it does for x2read, pyx2 and napix2
(`lib_x2cli::ReadOpenList`), so each address means the same in every tool.  A
key that stands nowhere answers at once and reads no record.  An address the
library would not read, such as a window beside a prefix other than `@..`,
prints `x2cli.read  bad_addr:...` with the reason.  A key read reports once,
`read.report` under the stream name of the address, also when its name matches
several streams, and also after a gateway refusal, with `nmsg:0`.  A key read
the library fails itself prints `x2cli.read  stream:<name>  comment:<reason>`
and sets exit code 1.  A background key read (`-bg`) returns the prompt at
once.  Bounded ranges complete on their own; a follow range
(`/public/anon@0..`, trailing `..`) tails until Ctrl-C, which cancels
the in-flight fetch and drops any pending ones.  `-q` suppresses the
per-message output and prints only a one-line `read.report` summary
(`nmsg` / `nbyte`) per stream.

`-inc:<regx>` prints only the records whose printed text contains a match of
`<regx>`, as `x2read -inc` does.  The regx is SQL-style: `%` matches any run of
characters, `_` any one, `\d`, `\w` and `\s` a digit, word or space character (a capital
negates), `\` before any other character makes it literal (`\%`, `\_`), and
`( ) [ ] |` group, list and choose as in a regx.  A
record prints as its `x2.Txnmsg` header line, then one indented line per message it
carries, each opening with the message's type, so `-inc` selects records by position,
time, type or payload:

```bash
read '/public/anon@0..eof' -inc:'stream_seq:42 '   # the record at position 42
read '/public/anon@0..eof' -inc:'x2.RawMsg'         # the records that carry an x2.RawMsg
read '/public/anon@0..eof' -q -inc:'x2.RawMsg'      # count them: read.report nmatch
```

A record that carries several messages prints whole when any one of them matches.  A
log record prints line by line, with no header, and each line prints when it contains a
match.  The gateway sends every record, and `-inc` selects what x2cli prints, so
`read.report` still counts every message read in `nmsg` and `nbyte`, and under `-inc`
adds `nmatch`, the records that matched, also under `-q`.  A regx that does not compile, such as
`-inc:'foo('`, prints `x2cli.read  bad_inc:...`, reads nothing and sets exit code 1.

`-bg` runs the read in the background: once its fetches are accepted the
prompt returns while they keep streaming, so a follow tail can run
alongside ordinary commands.  `read <pattern> -stop` closes every
background read whose stream name matches the regex `<pattern>` and
reports each one, so a background read can be stopped and restarted.
The `-showlog` option is itself a background read of `/sys/log-%`.

### Completing a verb with Tab
<a href="#completing-a-verb-with-tab"></a>

Tab on the first word of a line completes it against the verbs `help`
lists.  A prefix naming one verb is completed outright; a prefix naming
several advances as far as they are alike, and a second Tab lists them:

```
pa<Tab>          # nothing to insert -- passwd and path both begin "pa"
pa<Tab><Tab>     # passwd  path
pat<Tab>         # path
```

A verb marked hidden is not offered, matching what `help` shows without
`-v`.  A prefix matching no verb inserts nothing and leaves the line as
typed.

A later word that begins with a dash completes against the options that
verb takes, and only those:

```
read -ss<Tab>    # read -ssim
read -s<Tab>     # -ssim  -stop
stream -ap<Tab>  # stream -append
alarm -ap<Tab>   # nothing -- alarm takes no -append
```

A verb that takes a path takes it as its positional argument, and there
Tab completes against what the cluster holds:

```
ls /pub<Tab>          # ls /public/      -- a directory, ready to descend
cd /public/im<Tab>    # cd /public/imdb  -- a stream, the word is finished
read /public/an<Tab>  # read /public/anon
```

A directory completes with its trailing slash and a stream without one,
so the next thing typed continues the path in the first case and starts
a new word in the second.  A name that holds a blank, a bracket, a quote,
a backslash, a `#`, a `:` or a control byte goes in quoted; a quoted
directory keeps its quote open, so the name typed next continues it, and
Enter closes a quote left open at the end of the line, an option value's
quote (`-dir:"a b`) included.  Tab inside a closed quoted word keeps the
rest of the word inside the same quotes, and Tab before a word puts the
name in as a word of its own, its quote closed and a blank before the word
after it:

```
ls /public/my<Tab>      # ls "/public/my dir/
ls "/public/my dir/or<Tab>  # ls "/public/my dir/orders"
```

That answer has to come from the cluster, and Tab does not wait for it.
The first Tab in a directory nothing has been asked about completes to
nothing and starts the asking; the next one completes from what came
back, and so does every later Tab in that same directory.  A completion
is a hint here, never a promise.

Everything else — a filter, a node name, a process pattern — is left
alone.  Tab there inserts nothing rather than reaching for the names of
files on the machine x2cli happens to be running on.

### Repeating a command with Enter
<a href="#repeating-a-command-with-enter"></a>

Pressing Enter on an empty line repeats the last command, the way gdb
repeats its last step.  Watching a live system this way is the common
use: run `alarm`, then press Enter after each reply to sample again.

Repetition is safe only for a command with no side effect.  `node` with
no options merely displays nodes, but `node 2 -update -state:stopping` retires
one, and re-running it because Enter was pressed would retire it again.
Whether an invocation changed anything is known only to the handler that
executed it, so the handler reports the verdict: every command reply carries an
`x2rest.Cmdstat` status footer, and its `benign` field asserts that the
invocation had no side effect.  x2cli remembers the verdict of the last executed
command.  When the verdict is benign, Enter re-runs the command; otherwise
x2cli restates it instead of repeating it:

```bash
# last command: node 2 -update -state:stopping (not repeated, contains side effect)
```

A command whose verdict never arrived is treated as having a side
effect: one interrupted with ^C, one that timed out on some process, or
one answered by a gateway that predates the verdict.  An empty line that
cannot execute yet (the link is down, or a command is still in flight)
queues like any other line and resolves in arrival order, so it always
repeats the command that precedes it, never a later one.

### A lost reply ends a scripted run
<a href="#a-lost-reply-ends-a-scripted-run"></a>

When the connection closes while a command is in flight, x2cli prints
`x2cli.request_lost` beside the `x2cli.disconnected` line.  Nothing says
whether the command ran, and a re-send could run it twice, so a run whose
stdin is a pipe exits 1 there without reconnecting.  An interactive session
reports the loss and keeps its prompt, and a reconnect follows on the usual
backoff.

### A failed command ends a run under -e
<a href="#a-failed-command-ends-a-run-under-e"></a>

A script piped into x2cli runs every line, and a failed command sets the exit
code to 1 when the run ends:

```bash
x2cli -r <<'EOF'
path /public/fills -create
ls /public -l
EOF
echo "ls /public" | x2cli
```

With `-e`, the first failed command ends the run,
the way `sh -e` ends a script, so a line that assumes the lines before it took
effect never runs.  `x2topo -addnode -x2cli | x2cli -r -e` starts no node
after a refused `node -create -commit`.

### Which gateway answers
<a href="#which-gateway-answers"></a>

`-gw` is a comma-separated list of gateways and policies.  A gateway is written
`host:port`, a node index `N`, one gateway proc `N-P`, or a unix socket path,
and several joined by `|` are one element.  Naming none means every gateway
node of the local instance, and the default policy `random` starts at a random
one of them, so many sessions spread over the gateways; a gateway that refuses
the connection is skipped for the next one in the list.  x2cli reads `lb` and
`home` as `random`: it never moves a session, since a request in flight would
go unanswered on the new connection.  A verb answered from
the gateway's own tables -- `gw`, `conn`, a `session` filter -- describes the
gateway that was asked, so a script that compares runs names the gateway with
`-gw`, or passes `-gw:first` to ask node 0's every time.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

#### -gw -- Gateways to dial and a policy (first, random, lb, home), comma-separated
<a href="#-gw"></a>

#### -conn_timeout -- Connect timeout, sec (0 - system-defined)
<a href="#-conn_timeout"></a>

#### -conn_backoff -- Least time between two dials of one gateway, sec (0-immediate)
<a href="#-conn_backoff"></a>

#### -conn_max_retry -- Passes over the gateway set per outage; 0 tries each gateway once, then exits
<a href="#-conn_max_retry"></a>

#### -tlsconf -- TLS configuration to use
<a href="#-tlsconf"></a>

#### -async -- Do not wait for response after sending command
<a href="#-async"></a>

#### -echo -- Echo commands to stdout
<a href="#-echo"></a>

#### -showlog -- Show the node logs /sys/log-%, which root and the role admin read
<a href="#-showlog"></a>

Print the node log streams `/sys/log-%` of every node.  A stream holds each module's lines
on a logcat marked `publish` (`stderr`, `warn`, `x2alarm` alerts, `x2act` actions) and a
bridged userproc's stdout.  The streams admit root and the holders of the role `admin`,
so sign in as one of them (`-r` is root) to read them.
With `-showsrc` each line names the process that sent it.

#### -showsrc -- Show which process sent the message
<a href="#-showsrc"></a>

#### -at -- Prefix for subsequent commands
<a href="#-at"></a>

#### -user -- Authenticate as this principal, using a stored token
<a href="#-user"></a>

#### -env -- Cluster an address -gw reaches; picks the stored token
<a href="#-env"></a>

A gateway named by an address the instance does not list belongs to no known
cluster, so x2cli sends it no stored token and logs in as anon.  Name the cluster
with `-env:<cluster>`, or with `$X2ENV` for a tool that has no `-env` flag: a tool
that passes `-gw` on to the x2cli, x2read or x2write it runs leaves them `$X2ENV`.  `-token` presents a token outright and needs neither.

#### -r -- Authenticate as root; shorthand for -user:root
<a href="#-r"></a>

#### -e -- Stop at the first command that fails, the way sh -e does
<a href="#-e"></a>

#### -u -- (Troubleshooting) use unreliable messaging for commands
<a href="#-u"></a>

#### -token -- Present this token outright, instead of finding one for -user
<a href="#-token"></a>

#### -hb -- Ask for heartbeats and an idle deadline; -hb:N: none
<a href="#-hb"></a>

#### -hbtimeout -- Idle-drop deadline sec to ask for with -hb; 0 = framing default
<a href="#-hbtimeout"></a>

#### -ssim -- Print every reply as raw ssim tuples, as -ssim does for one command
<a href="#-ssim"></a>

#### -color -- When a table carries color
<a href="#-color"></a>

`auto` colors a table when stdout is a terminal.  `always` keeps the color when
x2cli writes to a pipe whose far end is a terminal, as a pty relayed to a browser
is.  `never` prints plain text.  Under `-ssim` no table is drawn, so `-color`
changes nothing.

#### -cluster -- Print the cluster name from the gateway hello, then exit
<a href="#-cluster"></a>

#### -term -- Escape control bytes of remote text even when output is not a tty
<a href="#-term"></a>
