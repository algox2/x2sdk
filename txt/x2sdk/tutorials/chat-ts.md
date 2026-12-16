---
order: 15
---

## A chat room in TypeScript
<a href="#a-chat-room-in-typescript"></a>

In [Tutorial 2](/txt/x2sdk/tutorials/tut02.md) you made a stream and wrote and
read it from the shell.  This tutorial uses one stream as a chat room, from a
TypeScript program built on the `ts/lib_x2cli` client.  The program is
[ts/x2cli/examples/chat.ts](/ts/x2cli/examples/chat.ts), about 180 lines.  It
prints the room's history, follows the room, and publishes each line you type
as `<name>: <line>`.

The program runs on the JavaScript event loop, which the
[TypeScript reference](/txt/x2sdk/reference/ts.md#the-event-loop) describes.
The chat has two kinds of input: an event from the client, and a line of
standard input.  It keeps its state in the fields of one object, and a handler
for each input changes those fields.

### Before you start
<a href="#before-you-start"></a>

You need Node 24 or newer and pnpm, and a local X2 started as
[Tutorial 1](/txt/x2sdk/tutorials/tut01.md) starts one.  Ubuntu's `nodejs`
package is older, so take Node from [nodejs.org](https://nodejs.org) and pnpm
with `npm install -g pnpm`, or run `sudo bin/x2sdk-prereq`, which installs every
toolchain of the SDK.

From the top directory, where the tools of the SDK run, ask the cluster for its
gateway's address, since a TypeScript program dials the gateway by address:

```
$ X2GW=$(x2cfg -gw)
$ echo $X2GW
127.0.0.1:16001
```

The output on this page is for a new room.  If another chat tutorial already
ran on this instance, the room holds its messages, and each run prints them
first.

Install the client's packages once, in `ts/x2cli`:

```
$ cd ts/x2cli
$ pnpm install
```

### Running it
<a href="#running-it"></a>

Run the program from `ts/x2cli` with `tsx`, which runs TypeScript directly.
Give it two lines as alice:

```
$ printf 'hi\nhow are you?\n' | pnpm exec tsx examples/chat.ts --gw $X2GW --name alice
alice: hi
alice: how are you?
```

The program printed its own two messages because it reads the room as well as
writing to it.  When its input ended, it waited until both had come back on the
room, then exited.  Now join as bob:

```
$ printf 'hello alice\n' | pnpm exec tsx examples/chat.ts --gw $X2GW --name bob
alice: hi
alice: how are you?
bob: hello alice
```

Bob joined after alice left, and he still saw her messages, because a member
reads the room from position 0.  Run it with no pipe to chat by hand, and open
a second terminal to talk to yourself.  Ctrl-D leaves the room.

### The program's state
<a href="#the-program-s-state"></a>

A `Chat` object holds everything the program knows about the room:

```typescript
creating = false; // the create of the room was sent and has not settled
open = -1n; // the room's open, in lane mode, which also reads it
sid = -1n; // the room's stream id, once the open answered
fetch = -1n; // the read of the room, from position 0 on
history = 0n; // the room's eof when the open first answered: a record below it is history
next = 0n; // the seqno the next message takes
unsent: string[] = []; // the messages typed and not yet published, in order
pending: string[] = []; // the messages published and not yet back on the room, in order
inputEnded = false; // standard input ended
```

`main` makes the client and the `Chat`, and connects each input to its
handler:

```typescript
const client = new Client({ gw, token: values.token, hb: true });
const chat = new Chat(client, values.room, values.name);
client.on((ev) => chat.event(ev));
const input = createInterface({ input: process.stdin });
input.on('line', (line) => chat.line(line));
input.on('close', () => chat.end());
client.start();
```

`hb: true` asks for heartbeats, so either side notices a dead link.  A request
that the client refuses returns the refusal, and every answer arrives later as
an event.

### Creating and opening the room
<a href="#creating-and-opening-the-room"></a>

The `authok` event says the gateway accepted the login.  With no token the
program logs in as `anon`, which may create and write streams under `/public`.
At the first login the chat creates the room with an `Admin`, the helper in
`ts/lib_x2cli/admin.ts` that sends cluster commands over the client:

```typescript
if (ev.kind === 'authok' && this.open < 0n && !this.creating) {
  this.creating = true;
  this.admin.createStream(this.room).then(
    () => this.created(),
    (err) => this.createFailed(err),
  );
}
```

`createStream` returns a promise that settles when the gateway ends the
command.  A create of a stream that already exists succeeds, so every member
creates the room on its first login.  A refused create rejects with an
`AdminError`, which carries the cluster's error text, and the chat exits with
it.  A create lost with the connection rejects with an `AdminLostError`, and
the chat sends it again on the next `authok`.

Once the room exists, `created` opens it in `lane` mode:

```typescript
this.open = this.must(this.client.open(this.room, { mode: 'lane' }));
```

The `lane` mode is the one `x2write` takes.  Several writers may hold the room
at once, and the cluster merges their records into one order.  That is what a
chat room needs: alice and bob both write, and every member reads the same
order.  A lane open also reads the room, so the chat needs one open.

The chat opens the room once.  After a lost connection the client logs in
again and opens the room again by itself, and the room's `opened` event comes
again.

### Reading and writing on each opened event
<a href="#reading-and-writing-on-each-opened-event"></a>

The `opened` event carries the room's stream id and its eof, the position the
next record takes.  Its handler does all of the chat's work on the room:

```typescript
if (this.sid < 0n) {
  this.sid = ev.sid;
  this.history = ev.eof;
  this.fetch = this.must(this.client.read(ev.sid, 0n, TAIL));
}
this.next = ev.eof;
this.unsent = [...this.pending, ...this.unsent];
this.pending = [];
this.publish();
```

The first `opened` marks where history ends, and starts a read of the whole
room.  The read runs from position 0 to the largest position, which means
"follow the tail".  The client carries the read across a lost connection, from
the position the chat has had.

Every `opened` says where the next message goes.  A message still pending may
have landed before the connection dropped, or not.  The room is a lane, whose
eof counts every member's messages, so the chat has no way to tell.  It moves
such messages back to `unsent` and sends them again from the eof.  A message
that landed then appears twice, which a chat room can live with.

### Publishing a message
<a href="#publishing-a-message"></a>

Each line of input becomes one message.  The line's handler appends it to
`unsent` and publishes:

```typescript
publish() {
  if (this.sid >= 0n && this.unsent.length > 0) {
    const ref = this.client.publish(this.sid, this.next, this.unsent.map(RawRecord));
    if (ref === undefined) {
      this.next += BigInt(this.unsent.length);
      this.pending.push(...this.unsent);
      this.unsent = [];
    }
  }
}
```

The producer numbers its records: the first goes at `next`, and each one after
it at the next seqno.  A line that arrives before the room opens waits in
`unsent`, and the first `opened` publishes it.  A publish that the client
refuses while the connection is down leaves the messages in `unsent`, and the
next `opened` publishes them from the new eof.

### Printing the room
<a href="#printing-the-room"></a>

The records arrive as `records` events under the read's request id.  The
handler prints each message:

```typescript
for (const msg of MessagesOf(ev, this.sid)) {
  const text = RawText(msg.payload) ?? '';
  console.log(text);
  if (msg.pos >= this.history && this.pending[0] === text) {
    this.pending.shift();
  }
}
```

`MessagesOf` gives the messages of a record, each with its position on the
room, and `RawText` reads a plain text payload.  A message that equals the
oldest pending one is the chat's own message coming back, so the handler takes
it off `pending`.  It compares only messages at or past `history`, the room's
eof when the room first opened.  Everything below that is history: bob may have
said `hi` yesterday, and that record must not count as the `hi` he just sent.

### Leaving
<a href="#leaving"></a>

When the input ends, the program waits until its own messages have come back
on the room.  Without that wait it could exit before printing them, and its
output would depend on timing.  The end of input and every `records` event
check whether the wait is over:

```typescript
leaveMaybe() {
  if (this.inputEnded && this.unsent.length === 0 && this.pending.length === 0) {
    this.client.leave();
  }
}
```

`leave` ends the client, and the client's `ended` event follows with the reason
`Success`, on which the program exits.  Any other `ended` reason, or a gateway
that ends the room's write role or refuses the room, ends the program with an
error.

### Next
<a href="#next"></a>

The same chat room exists in [Go](/txt/x2sdk/tutorials/chat-go.md),
[Rust](/txt/x2sdk/tutorials/chat-rs.md),
[Python](/txt/x2sdk/tutorials/chat_py.md) and
[Java](/txt/x2sdk/tutorials/chat-java.md), and the programs can share a room.
The [TypeScript reference](/txt/x2sdk/reference/ts.md) documents every call and
event of the `Client`, and the `Writer` and the `Reader`.  A `Writer` keeps a
producer's next seqno for it.  `tsx2read.ts` and `tsx2write.ts` in `ts/x2cli`
are x2read and x2write built on the `Client`.
