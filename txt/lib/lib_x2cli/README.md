## lib_x2cli - Client library for connecting to X2


### Connection retry budget
<a href="#connection-retry-budget"></a>

The library connects to one gateway at a time and drives the session from
the process main loop.  Three fields of `lib_x2cli.Cmdline` decide what
happens when a connection attempt fails or an established connection
drops:

- `conn_max_retry` — passes over the gateway set per outage; 0 tries each gateway once, then exits
- `conn_backoff` — least time interval between connection attempts, sec (0 - immediate)
- `conn_timeout` — connect-attempt deadline, sec (0 - none)

All three default to 0, so a client that never touches them exits once
every gateway of its set has failed it: the library logs
`<procname>.disconnected` (or `<procname>.connect_error` when the connect
itself failed), sets exit code 1, and ends the main loop.  To an operator this failure reads like
an application crash, so a client that is meant to outlive a gateway
restart must set the budget explicitly.

A long-lived client sets `conn_max_retry` to the number of attempts one
outage may consume, and `conn_backoff` to the pause between attempts.
The budget is per outage: it resets on every successful connect, so it
bounds one outage rather than the life of the process.  When several
gateway addresses are installed, a failed attempt moves its gateway to
the back of the rotation, so one dead gateway costs one backoff interval
rather than the whole budget.  With heartbeats requested (`hb`), a
gateway that stays silent for 10 seconds on a TCP connection counts as
a disconnect and draws on the same budget.  A connection over the shm
bridge never judges silence: it ends when the gateway closes it, or
when the gateway's supervisor ends the client after the gateway dies.  An interactive client (`interactive`) retries
forever; the prompt owns the session and the user cancels it.  Failures
a retry cannot cure — a signature or fsid mismatch, an authentication
rejection, a fatal gateway error — cancel the budget and exit regardless
of it.

The default is fail-fast because the in-tree programs that embed the
library directly want exactly that: `x2lat` and `x2bench` are
measurements, and a reconnect in the middle of a run would silently
invalidate the result.  The general-purpose tools built on the library —
`x2cli`, `x2read`, `x2write` — carry a survivable default on their own
command lines (`-conn_max_retry:6`, `-conn_backoff:10`) and copy it in,
so their users survive a gateway restart without any flags.

### Sync and close
<a href="#sync-and-close"></a>

A writer asks where its stream ends with `Sync`, and closes it with
`CloseStream`.  Both take the stream's id or its write handle and return at
once.  The answers, a `GUSyncMsg` with the eof and a `GUCloseStreamMsg` with
reason `userreq`, reach the app through `h_msg`.  A close answered means every
record published before it got past the gateway.

The library holds each sync and close until its answer comes.  When the stream
opens again after a lost connection, the sync and then the close go out again
under the new write handle, before the app hears of the re-open.  So the app
asks once and gets one answer, however often its gateway went away in between.

### Two opens of one stream
<a href="#two-opens-of-one-stream"></a>

An app may open one stream twice on its session, say for read and then for
append.  Each open holds the stream with the role its mode asks for, and each
answer reaches the app under its own request id.  The write handle is the one
the append or lane open's answer gave.

`CloseOpen` ends one open and keeps the stream for the others, with their
roles.  The library closes the stream on the gateway only when no open holds it
any more, and the close's `GUCloseStreamMsg` with reason `userreq` reaches the
app.  After a lost connection the stream opens again once for each role held,
the write role first, so a reader and a writer on one session both carry on.
`CloseStream` still closes the stream for every open that holds it.

NOTE: #1774; TBD if this is the final approach.
