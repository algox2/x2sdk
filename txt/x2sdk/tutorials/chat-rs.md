## Tutorial: a chat room in Rust
<a href="#tutorial-a-chat-room-in-rust"></a>

In [Tutorial 2](/txt/x2sdk/tutorials/tut02.md) you made a stream and wrote and
read it from the shell.  This tutorial uses one stream as a chat room, from a
Rust program built on the `rs/x2` client.  The program is
[rs/x2/examples/chat.rs](/rs/x2/examples/chat.rs), about 250 lines.  It prints
the room's history, follows the room, and publishes each line you type as
`<name>: <line>`.

### Before you start
<a href="#before-you-start"></a>

You need Rust 1.88 or newer, and a local X2 started as
[Tutorial 1](/txt/x2sdk/tutorials/tut01.md) starts one.  Ubuntu's `cargo`
package is older, so install Rust with [rustup](https://rustup.rs), or run
`sudo bin/x2sdk-prereq`, which installs every toolchain of the SDK.  Ask the
cluster for its gateway's address, since a Rust program dials the gateway by
address:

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

Run the example with cargo from the `rs` directory, which holds the workspace.
Give it two lines as alice:

```
$ cd rs
$ printf 'hi\nhow are you?\n' | cargo run -q --example chat -- --gw $X2GW --name alice
alice: hi
alice: how are you?
```

The program printed its own two messages because it reads the room as well as
writing to it.  When its input ended, it waited until both had come back on the
room, then exited.  Now join as bob:

```
$ printf 'hello alice\n' | cargo run -q --example chat -- --gw $X2GW --name bob
alice: hi
alice: how are you?
bob: hello alice
```

Bob joined after alice left, and he still saw her messages, because a member
reads the room from position 0.  Run it with no pipe to chat by hand, and open
a second terminal to talk to yourself.  Ctrl-D leaves the room.

### How the program runs
<a href="#how-the-program-runs"></a>

The program runs on the client's event loop, `x2::run`, which the
[Rust reference](/txt/x2sdk/reference/rs.md#the-loop) describes.  The loop
calls the program's handler with each event, such as a stream that opened or a
record that arrived.  Besides the gateway and a timer, the loop waits on the
lines of standard input, which the program registers with `Input::lines`.
The program's `run` sets this up and calls `x2::run`, which returns when the
program leaves:

```rust
let opts = Options {
    token: args.token.clone(),
    ..Options::new(&args.gw)
};
let mut chat = Chat {
    room: args.room.clone(),
    name: args.name.clone(),
    ..Chat::default()
};
let stdin = Input::lines(BufReader::new(io::stdin()), Chat::line, Chat::input_end);
x2::run(&opts, &mut chat, vec![stdin])
```

`Options::new` takes the gateway's address.  With no token the program logs in
as `anon`, which may write to `/public`.  The options ask for heartbeats, so
the client and the gateway each notice a dead link.  A connection that drops
is dialed again, and the client opens the program's streams again on the new
connection.

The program's state is the fields of `Chat`, which only the handler and the
line functions touch.

### Opening the room
<a href="#opening-the-room"></a>

The first event is `AuthOk`, when the connection logs in.  The handler creates
the room there, once, with an `x2::Admin`:

```rust
Event::AuthOk { .. } if self.create.is_none() => {
    let id = c.request_id();
    self.create = Some(id);
    if let Err(r) = self.admin.create_stream(c, id, &self.room) {
        c.fail(refused("create", r));
    }
}
```

`c` is the `Client`, which every request goes through.  A request returns at
once, and its answer comes later as an event, under the request id the program
picked.  A request the client refuses returns a `Refusal`, and `refused` turns
it into the text the program ends with.  A create of a room that exists leaves
the room as it is, so every member creates the room it joins.

The handler first hands each event to the Admin, which returns the commands
that the event ended.  Once the create ends, the program opens the room:

```rust
match end.result {
    Err(AdminFail::Lost) => self.create = None,
    Err(e) => c.fail(e),
    Ok(()) => {
        let id = c.request_id();
        self.open = Some(id);
        if let Err(r) = c.open(id, &self.room, Openmode::lane, 0) {
            c.fail(refused("open", r));
        }
    }
}
```

A create that the cluster refuses ends the program with the cluster's error.
A lost connection ends the create with `AdminFail::Lost`, and the program
creates the room again at the next login.  An open in lane mode takes the role
`x2write` takes.  Several writers may hold the room at once, and the cluster
merges their records into one order.  That is what a chat room needs: alice
and bob both write, and every member reads the same order.  After a lost
connection the client opens the room again by itself, so the program opens it
once.

### Reading the room
<a href="#reading-the-room"></a>

The open's answer is `Opened`, which names the room's stream and its eof, the
position past its last record.  The first answer starts the read of the room
from position 0 to the live tail, so a member who joins late sees the history:

```rust
if self.sid.is_none() {
    self.sid = Some(m.stream_id);
    self.history = m.eof;
    ...
    if let Err(r) = c.fetch(id, m.stream_id, 0, x2::TAIL, flags) {
        c.fail(refused("fetch", r));
    }
}
```

Each record the read delivers arrives as `Records`.  A record holds one or more
messages, and `x2::messages` takes them out, each with its position on the
room:

```rust
for rec in x2::messages(&r, sid) {
    println!("{}", String::from_utf8_lossy(rec.data));
    ...
}
```

### Publishing a message
<a href="#publishing-a-message"></a>

Each line becomes a message, which waits in `unsent` until it goes out:

```rust
fn line(&mut self, c: &mut Client, line: Vec<u8>) {
    ...
    self.unsent.push_back(text);
    self.publish(c);
}
```

`publish` sends the unsent messages in order, each as one record at the next
seqno, and moves each to `pending`, the messages sent that have not come back
on the room:

```rust
while let Some(text) = self.unsent.front() {
    if c.publish(sid, self.next, &x2::raw_record(text)).is_err() {
        return;
    }
    self.next += 1;
    self.pending.extend(self.unsent.pop_front());
}
```

A publish that the client cannot take returns a refusal, and the message stays
unsent.  The room may not be open yet, or the connection may be down, and the
next `Opened` publishes it.  Pubcredit may have no room for it, and `PubRoom`
publishes it once the gateway makes room.

### After a lost connection
<a href="#after-a-lost-connection"></a>

The program numbers its records itself, starting at the eof that `Opened`
reports.  When the connection drops, the client dials again and opens the room
again, and `Opened` comes again with the eof the room holds now.  The messages
in `pending` may or may not have landed before the drop, and the room's eof
counts every writer, so the program cannot tell which.  It moves them back to
`unsent` and publishes them from the new eof:

```rust
self.next = m.eof;
while let Some(text) = self.pending.pop_back() {
    self.unsent.push_front(text);
}
self.publish(c);
```

A message that had landed then shows twice.  The handler runs before the loop
takes another line, so no message goes out at a position from before the drop.

### Waiting for your own messages
<a href="#waiting-for-your-own-messages"></a>

When the input ends, the program waits until its own messages have come back
on the room.  Without that wait it could exit before printing them, and its
output would depend on timing.

The handler of `Records` compares each message it prints with the oldest
message in `pending`, and takes it off when they match.  It compares only
messages at or past `history`, the room's eof when it first opened.  Everything
below that is history: bob may have said `hi` yesterday, and that record must
not count as the `hi` he just sent.

```rust
if rec.seq >= self.history
    && self.pending.front().map(Vec::as_slice) == Some(rec.data)
{
    self.pending.pop_front();
}
```

Once the input has ended and nothing is unsent or pending, the program calls
`c.leave()`.  The client hangs up, and `x2::run` returns.

### Next
<a href="#next"></a>

The same chat room exists in [Go](/txt/x2sdk/tutorials/chat-go.md),
[Python](/txt/x2sdk/tutorials/chat_py.md),
[TypeScript](/txt/x2sdk/tutorials/chat-ts.md) and
[Java](/txt/x2sdk/tutorials/chat-java.md), and the programs can share a room.
[The Rust client reference](/txt/x2sdk/reference/rs.md) lists every call and
event, and [rsx2read](/rs/x2/src/bin/rsx2read/main.rs) and
[rsx2write](/rs/x2/src/bin/rsx2write.rs) are smaller programs built on the
same loop.
