---
order: 13
---

## A chat client in Python
<a href="#a-chat-client-in-python"></a>

In this tutorial you run a chat room on one stream with
[py/examples/chat.py](/py/examples/chat.py), and follow one line through the
program.  The program uses `py/x2`, the pure-Python client of the SDK.  The
same chat exists in each language of the SDK, so the page for another
language reads the same.  [Tutorial 1](/txt/x2sdk/tutorials/tut01.md) shows how
to start and stop the local instance, and
[Tutorial 2](/txt/x2sdk/tutorials/tut02.md) shows streams from the shell.

The commands below are live.  `abt_md -tut` runs them in a sandbox when this page
is rebuilt, and the output shown is the output of that run.

### Starting the instance
<a href="#starting-the-instance"></a>

Start a fresh one-node instance in the background.  The chat creates the stream
that holds the room:

```
inline-command: x2sup -temp -daemon </dev/null >/dev/null
```

The client dials the gateway by host and port.  `x2cfg -gw` prints the address
of the instance's gateway, and the commands below pass it to the chat with
`-gw`.

### Saying the first line
<a href="#saying-the-first-line"></a>

Run the chat as ann, with one line on its standard input:

```
inline-command: echo 'hello, is anyone here?' | py/examples/chat.py -gw $(x2cfg -gw) -name ann
ann: hello, is anyone here?
```

The room was empty, so the chat printed only ann's own line.  It printed the
line when the line came back from the stream, and then it exited.

### Joining the room
<a href="#joining-the-room"></a>

Run the chat as bob, with two lines:

```
inline-command: printf 'hi ann\nI just got here\n' | py/examples/chat.py -gw $(x2cfg -gw) -name bob
ann: hello, is anyone here?
bob: hi ann
bob: I just got here
```

bob's chat printed the room from its first record, so bob sees what ann said
before he joined.  Run two chats in two terminals, with no input redirected,
and each prints the other's lines as they arrive.  End a chat with Ctrl-D.

### Following one line through the program
<a href="#following-one-line-through-the-program"></a>

The program runs on the client's event loop, `x2.run`, which the
[Python reference](/txt/x2sdk/reference/py.md#the-loop) describes.  Besides the
gateway and a timer, the loop waits on the lines of standard input, which the
program registers with `x2.lines`.  `x2.run` returns when the chat leaves.  It
raises when the client ends for another reason, such as a gateway that never
answers:

```python
chat = Chat(args.room, args.name)
try:
    x2.run(x2.Options(args.gw, token=args.token), chat.handle,
           [x2.lines(sys.stdin.buffer, chat.line, chat.end)])
except x2.X2Error as e:
    print('chat: %s' % e, file=sys.stderr)
    return 1
```

The chat keeps its state in the fields of one object, `Chat`, which only its
handlers touch.  `chat.handle` takes each event of the room, and `chat.line` and
`chat.end` take each line of standard input and its end.  Each of them gets the
client, `c`, through which it makes its requests, and every request returns at
once.

At the login, the chat creates the room with an `x2.Admin`.  A create of a room
that exists leaves the room as it is, so every member creates the room it
joins:

```python
if isinstance(e, x2.AuthOk) and self.create_rid is None:
    self.create_rid = c.rid()
    self.admin.create_stream(c, self.create_rid, self.room)
```

`chat.handle` first hands each event to the Admin, which returns the commands
that the event ended.  Once the create ends, the chat opens the room for
writing in lane mode.  The client opens it again by itself after a lost
connection, so the chat opens it once:

```python
if isinstance(end.err, x2.AdminLost):
    self.create_rid = None
elif end.err is not None:
    raise end.err
else:
    self.open_rid = c.rid()
    c.open(self.open_rid, self.room, 'lane')
```

A create that the cluster refuses ends the chat with the cluster's error.  A
lost connection ends the create with `x2.AdminLost`, and the chat creates the
room again at the next login.

The answer to the open is an `Opened` event.  It carries the room's eof, the
position past its last record.  The first answer starts a read of the room from
position 0 that follows its tail, and keeps the eof as the end of the history.
Every answer, the first and each one after a lost connection, says where the
chat's next record goes.  The lines that did not come back from the room go
again from there:

```python
if self.sid is None:
    self.sid = e.sid
    self.history = e.eof
    self.fetch_rid = c.rid()
    c.fetch(self.fetch_rid, self.sid, 0, x2.TAIL, x2.fetch_flags(acklevel=1))
self.next = e.eof
self.unsent = self.pending + self.unsent
self.pending = []
self.publish(c)
```

A line of standard input becomes `NAME: LINE` in the list of lines not sent,
and the chat publishes the list from its next seqno.  The lines that went out
move to `pending`, where they wait to come back from the room:

```python
ref = c.publish(self.sid, self.next, [x2.raw(t) for t in self.unsent])
nsent = len(self.unsent)
if ref is not None and ref.why in (x2_gen.Refusal_why_no_room, x2_gen.Refusal_why_not_open):
    nsent = ref.seq - self.next
```

A publish that the client refuses returns the refusal at once.  Its `why` is
one of the generated constants in `gen.x2_gen`.  Pubcredit may
take some of the lines only, and the refusal's `seq` names the first one that
did not go out; a `PubRoom` event publishes the rest.  While the room is not
open on a connection, no line goes out, and the next `Opened` publishes them.

The read delivers each record as a `Records` event.  The chat prints each line,
and takes its own line off `pending` when it comes back:

```python
for rec in e.messages(self.sid):
    self.out.write(rec.data + b'\n')
    self.seen = rec.seq + 1
    if self.pending and rec.data == self.pending[0]:
        self.pending.pop(0)
```

At the end of standard input, the chat leaves once it printed the history and
every line it said came back from the room.  `c.leave()` ends the client, and
`x2.run` returns.

So a line that bob typed travels from his standard input through the gateway
into the stream, and back to his chat through the read.  Every other chat in
the room takes it from the stream in the same way.  When ann says a line
between two of bob's, the room's positions move past the count of bob's lines.
Each chat's seqnos count its own records on its connection, from the eof that
its open answered, and the cluster puts both chats' lines in one order.

### Stopping the instance
<a href="#stopping-the-instance"></a>

```
inline-command: echo 'runlevel -update -target:shutdown' | x2cli -r
from       runlevel  target
x2txn-0-0  service   shutdown
```
