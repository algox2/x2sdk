---
order: 11
---

## A chat room in Go
<a href="#a-chat-room-in-go"></a>

In [Tutorial 2](/txt/x2sdk/tutorials/tut02.md) you made a stream and wrote and
read it from the shell.  This tutorial uses one stream as a chat room, from a
Go program built on the `go/x2` client.  The program is
[go/examples/chat](/go/examples/chat/main.go), about 150 lines.  It prints the
room's history, follows the room, and publishes each line you type as
`<name>: <line>`.

### Before you start
<a href="#before-you-start"></a>

You need Go 1.21 or newer, which Ubuntu's `golang-go` package provides, and a
local X2 started as [Tutorial 1](/txt/x2sdk/tutorials/tut01.md) starts one.
Ask the cluster for its gateway's address, since a Go program dials the
gateway by address:

```
$ X2GW=$(x2cfg -gw)
$ echo $X2GW
127.0.0.1:16001
```

The output on this page is for a new room.  If another chat tutorial already
ran on this instance, the room holds its messages, and each run prints them
first.

### Running it
<a href="#running-it"></a>

Run the program from the `go` directory, which holds the module.  Give it two
lines as alice:

```
$ cd go
$ printf 'hi\nhow are you?\n' | go run ./examples/chat --gw $X2GW --name alice
alice: hi
alice: how are you?
```

The program printed its own two messages because it reads the room as well as
writing to it.  When its input ended, it waited until both had come back on the
room, then exited.  Now join as bob:

```
$ printf 'hello alice\n' | go run ./examples/chat --gw $X2GW --name bob
alice: hi
alice: how are you?
bob: hello alice
```

Bob joined after alice left, and he still saw her messages, because a member
reads the room from position 0.  Run it with no pipe to chat by hand, and open
a second terminal to talk to yourself.  Ctrl-D leaves the room.

### The loop
<a href="#the-loop"></a>

The program runs on the client's event loop, `x2.Run`, which the
[Go reference](/txt/x2sdk/reference/go.md#the-loop) describes.  Besides the
gateway and a timer, the loop waits on the lines of standard input, which the
program registers with `x2.Lines`:

```go
ch := &chat{name: *name, room: *room}
opts := x2.Options{Gw: []string{*gw}, Token: *token, Heartbeat: true, Pubcredit: true, ConnMaxRetry: 30, ConnBackoff: time.Second, ConnTimeout: 10 * time.Second}
if err := x2.Run(opts, ch.event, x2.Lines(os.Stdin, ch.line, ch.end)); err != nil {
```

The loop calls `ch.event` with each event of the client, `ch.line` with each
line of input, and `ch.end` once the input ends.  All three run on the loop's
goroutine, one at a time, so the program's state is the plain fields of one
struct, with no lock:

```go
type chat struct {
	name    string
	room    string
	admin   x2.Admin       // creates the room
	asked   bool           // the create went out
	opened  bool           // the room's first Opened came
	sid     x2gen.StreamId // the room's stream id
	history uint64         // the room's eof at the first open: a message below it is history
	next    uint64         // the seqno the next message takes
	unsent  [][]byte       // messages typed and not yet published
	pending [][]byte       // messages published that have not come back on the room, oldest first
	done    bool           // the input ended
}
```

With no token the program logs in as `anon`, which may write to `/public`.  `Heartbeat: true` has the client and the gateway exchange
a heartbeat every second, so either side notices a dead link within ten
seconds.  A connection that drops is dialed again, up to `ConnMaxRetry` passes
over the gateways.

### Opening the room
<a href="#opening-the-room"></a>

The events are the types of `x2.Event`, which the handler reads with a type
switch.  Each holds a message of the generated codec, `x2gen`, and reads its
fields through it.  `x2.AuthOk` says the client logged in, and the program
creates the room with an `x2.Admin`:

```go
case x2.AuthOk:
	if !ch.asked {
		ch.asked = true
		ch.admin.CreateStream(c, c.RequestId(createValue), ch.room)
	}
```

The program picks the request id of each request; `c.RequestId(3)` puts the
value 3 under the client's proc id.  A create of a room that exists leaves the
room as it is, so every member creates the room it joins.  The handler first
hands each event to the Admin, which returns the commands that the event ended:

```go
for _, end := range ch.admin.Handle(ev) {
	ch.created(c, end)
}
```

Once the create ends, the program opens the room:

```go
switch {
case errors.Is(end.Err, x2.ErrAdminLost):
	ch.asked = false
case end.Err != nil:
	c.Fail(end.Err)
default:
	c.Open(c.RequestId(openValue), x2gen.Openmode_lane, 'A', ch.room)
}
```

A create that the cluster refuses ends the program with the cluster's error.
A lost connection ends the create with `x2.ErrAdminLost`, and the program
creates the room again at the next `x2.AuthOk`.  A lane open takes the role `x2write`
takes.  Several writers may hold the room at once, and the cluster merges
their records into one order.  The open lets the program read the room as
well, so one open serves both.  `x2.AuthOk` comes again after every lost
connection, and the client opens the room again by itself, so the program
opens it once.

### Reading the room
<a href="#reading-the-room"></a>

The gateway answers the open with `x2.Opened`, which carries the room's
stream id and its eof.  The first answer starts a fetch from position 0 to the
live tail, `x2.Tail`:

```go
case x2.Opened:
	if !ch.opened {
		ch.opened = true
		ch.sid = e.StreamId
		ch.history = e.Eof
		var flags x2gen.FetchFlags
		flags.SetAcklevel(1)
		c.Fetch(c.RequestId(fetchValue), ch.sid, 0, x2.Tail, flags)
	}
```

Position 0 is the first record, so a member who joins late sees the history.
The eof of that first answer is where the history ends, and the program keeps
it.  Each record of the room arrives as `x2.Records`, and `x2.EachMessage`
walks its messages:

```go
case x2.Records:
	x2.EachMessage(e, ch.sid, func(rec *x2.Rec) bool {
		fmt.Printf("%s\n", rec.Data)
		...
		return true
	})
```

`rec.Data` is the message, and `rec.Seq` is its position on the room.  The
client carries the fetch across a lost connection, from where it got to, so
the program sees each message once.

### Publishing a message
<a href="#publishing-a-message"></a>

Each line of input becomes one message, which waits on the `unsent` list:

```go
func (ch *chat) line(c *x2.Client, line []byte) {
	if len(line) > 0 {
		ch.unsent = append(ch.unsent, []byte(ch.name+": "+string(line)))
		ch.publish(c)
	}
}
```

`publish` publishes each waiting message at the next seqno, and moves it to
the `pending` list, where it waits to come back on the room:

```go
for ch.opened && len(ch.unsent) > 0 {
	if c.Publish(ch.sid, ch.next, x2.RawRecord(ch.unsent[0])) != nil {
		return
	}
	ch.next++
	ch.pending = append(ch.pending, ch.unsent[0])
	ch.unsent = ch.unsent[1:]
}
```

The producer numbers its records, and the gateway drops a record at a seqno
the room holds already.  `Publish` returns at once, with the client's refusal
or nil.  A refusal leaves the message waiting.  When pubcredit has no room,
`x2.PubRoom` says when to publish again.  When the connection is down, the
next `x2.Opened` publishes it.

### After a lost connection
<a href="#after-a-lost-connection"></a>

When the connection drops, the client dials again and opens the room again,
and the gateway answers with another `x2.Opened`.  Its eof is where the room
ends now, so the next message goes there:

```go
ch.next = e.Eof
ch.unsent = append(ch.pending, ch.unsent...)
ch.pending = nil
ch.publish(c)
```

The messages on the `pending` list go again, since each one may or may not
have reached the room before the connection dropped.  A message that did
shows twice, which a chat room can live with.  The loop hands the program
this `x2.Opened` before it takes the next line, so a message never goes out
at a seqno from before the reopen.

### Waiting for your own messages
<a href="#waiting-for-your-own-messages"></a>

When the input ends, the program waits until its own messages have come back
on the room.  Without that wait it could exit before printing them, and its
output would depend on timing.

The record handler compares each message it prints with the oldest message on
the `pending` list, and takes that message off when they match.  It compares
only messages at or past `ch.history`.  Everything below that is history: bob
may have said `hi` yesterday, and that record must not count as the `hi` he
just sent.

```go
if rec.Seq >= ch.history && len(ch.pending) > 0 && bytes.Equal(ch.pending[0], rec.Data) {
	ch.pending = ch.pending[1:]
}
```

The end of the input sets `ch.done`, and the program leaves once both lists
are empty:

```go
func (ch *chat) leaveMaybe(c *x2.Client) {
	if ch.done && len(ch.unsent) == 0 && len(ch.pending) == 0 {
		c.Leave()
	}
}
```

`Leave` ends the client, and `x2.Run` returns nil.  A gateway that takes the
room's write role away, or refuses the open, ends the run with `c.Fail`, and
`x2.Run` returns that error.

### Next
<a href="#next"></a>

The same chat room exists in [Rust](/txt/x2sdk/tutorials/chat-rs.md),
[Python](/txt/x2sdk/tutorials/chat_py.md),
[TypeScript](/txt/x2sdk/tutorials/chat-ts.md) and
[Java](/txt/x2sdk/tutorials/chat-java.md), and the programs can share a room.
The [Go reference](/txt/x2sdk/reference/go.md) lists every call and event, and
[gox2read](/go/cmd/gox2read/main.go) and [gox2write](/go/cmd/gox2write/main.go)
are smaller programs built on the loop.
