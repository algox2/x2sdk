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
gateway that stays silent on a TCP connection for the deadline it granted at
connect (`GUConnectMsg.hbtimeout`, 10 seconds by default) counts as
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

### Requests
<a href="#requests"></a>
The library also holds the requests of an app: its reads, its writers and its
cluster commands, and the handling of the gateway's answers to them.  The clients
that load lib_x2cli into another language, [pyx2](/txt/so/pyx2/README.md) and
[napix2](/txt/so/napix2/README.md), build their objects on these records.  Each
client keeps its own objects, its argument reading and its way to wait.

| Record   | What it is |
| -------- | ---------- |
| `FRead`  | A read: one open of a stream spec, and one fetch for each stream it answers with |
| `FWrite` | A writer: one open of a stream for publishing |
| `FCmd`   | A cluster command line, until its end-of-request |
| `FWait`  | A caller that waits for something the main loop decides, until a deadline |

- A read copies each message once, into its current batch.  The client takes the
  batch whole, and the read starts a new one.  The reads hold at most `readbuf`
  bytes that no caller has taken.
- A writer formats each publish into the connection's out-buffer.  The client
  waits for the open, the pubcredit and room in the out-buffers, in its own way.
- A command's verdict is the status of the `x2rest.Cmdstat` line it prints.
- Each message the library tells the app reaches the requests (`lib_x2cli.ReqIn`)
  before `h_msg`; each login, outflow and lost connection reaches them before
  `h_auth_ok`, `h_outflow` and `h_disconnect`.  With no request open, a program
  that sets those hooks sees no change.
- A checkpoint reader's sequence calls `h_ckpt_input`, `h_ckpt_state`,
  `h_ckpt_snap` and `h_ckpt_reset`, which carry the message.  During
  `h_ckpt_input`, `FCkpt.c_cur` names the message's input stream,
  `CkptInputSeq` and `CkptPartSeq` give its stream and partition positions, and
  `FCkpt.seq_time` and `FCkpt.event_time` its times.  Each client sets the
  four hooks itself and calls its program's callback from them, inside the pass.
  It sets `in_ckptcall` for the length of the callback, so a read or writer that
  the callback drops is released after the step.  A callback that failed calls
  `CkptFail`, so no checkpoint counts the record it failed on.  A client sets
  `h_ckpt_reset` only for a program that can empty its state.

A client uses the requests in one of two ways:
1. A client that waits inside the main loop sets `h_wake`, which a handler calls
   when it changes what a caller may wait on.  pyx2 ends the slice of the main
   loop that a Python call waits in.
2. A client that runs the main loop from an outer event loop makes a wait for each
   caller (`WaitMake`, with a token of its own), calls `WaitDecide` after each
   pass, and settles each decided wait in `h_settle`.  napix2 does this: the token
   is a promise.

Caveats:
- The waits cover the login, the close, a writer's room and flush, a read's open
  and next batch, a checkpoint run, and a cluster command, which goes out at the
  login when made before it.
- A client whose caller never waits holds each publish in its writer
  (`PublishHold`); a step of the main loop sends it once the stream is open, the
  pubcredit admits it and the out-buffers hold under a megabyte.
- An app's request ids carry the process's proc id and count from 2; the
  library's own requests, the checkpoint reader's included, count from 2^40,
  so the two sets never meet.  The proc id is the one a `-proc` attach names,
  and 0 for a client over a socket.
