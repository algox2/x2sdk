## Tutorial: a chat room in Java
<a href="#tutorial-a-chat-room-in-java"></a>

In [Tutorial 2](/txt/x2sdk/tutorials/tut02.md) you made a stream and wrote and
read it from the shell.  This tutorial uses one stream as a chat room, from a
Java program built on the `java/x2` client.  The program is
[java/examples/Chat.java](/java/examples/Chat.java), about 200 lines.  It
prints the room's history, follows the room, and publishes each line you type
as `<name>: <line>`.

### Before you start
<a href="#before-you-start"></a>

You need a JDK for Java 17 or newer, such as Ubuntu's `openjdk-17-jdk-headless`
package, and a local X2 started as
[Tutorial 1](/txt/x2sdk/tutorials/tut01.md) starts one.  The client needs only
the JDK.  Ask the cluster for its gateway's address, since a Java program dials
the gateway by address:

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

Compile the client and the example together from the top of the repository:

```
$ javac --release 17 -d build/java java/gen/*.java java/x2/x2cli/*.java java/x2/*.java java/examples/Chat.java
```

Then give the program two lines as alice:

```
$ printf 'hi\nhow are you?\n' | java -cp build/java Chat --gw $X2GW --name alice
alice: hi
alice: how are you?
```

The program printed its own two messages because it reads the room as well as
writing to it.  When its input ended, it waited until both had come back on the
room, then exited.  Now join as bob:

```
$ printf 'hello alice\n' | java -cp build/java Chat --gw $X2GW --name bob
alice: hi
alice: how are you?
bob: hello alice
```

Bob joined after alice left, and he still saw her messages, because a member
reads the room from position 0.  Run it with no pipe to chat by hand, and open
a second terminal to talk to yourself.  Ctrl-D leaves the room.

### The loop
<a href="#the-loop"></a>

The program runs on the client's event loop, `Loop.run`, which the
[Java reference](/txt/x2sdk/reference/java.md#running-the-loop) describes.
Besides the gateway and a timer, the loop waits on the lines of standard input,
which the program registers with `Input.lines`:

```java
Options opts = new Options(gw);
opts.token = token;
Chat chat = new Chat(room, name);
Loop.run(opts, chat, Input.lines(System.in, chat::line, chat::end));
```

`Loop.run` dials the gateway and logs in, and returns once the program leaves.
With no token the program logs in as `anon`, which may create and write streams
under `/public`.  The
client exchanges a heartbeat with the gateway every second, so either side
notices a dead connection within ten seconds, and it dials a dropped connection
again.

The loop hands each event of the client to the program's `event` method, and
each line to `line`.  The program keeps its state in plain fields, since only
these methods touch them.

### Creating and opening the room
<a href="#creating-and-opening-the-room"></a>

The program creates the room on the first login, with an `x2.Admin`.  An
`Admin` sends cluster commands through the client, and reports each command's
end when the program hands it the client's events:

```java
for (AdminEnd end : admin.handle(ev)) {
    created(c, end);
}
if (ev instanceof Event.AuthOk && !createSent) {
    createSent = true;
    check(c, admin.createStream(c, CREATE, room));
}
```

`CREATE` is the create's request id, which the program picks.  A create of a
stream that already exists succeeds, so every member creates the room it joins.
When the create ends, `created` opens the room:

```java
private void created(Client c, AdminEnd end) {
    if (end.error() instanceof AdminLost) {
        createSent = false;
    } else if (end.error() != null) {
        c.fail(end.error());
    } else {
        check(c, c.open(OPEN, room, x2.Openmode.lane, 'A'));
    }
}
```

A refused create ends with an `AdminError`, which carries the cluster's error
text, and the program fails with it.  A create lost with the connection ends
with `AdminLost`, and the program sends it again at the next login.

`OPEN` is the open's request id.  A lane open is the
open `x2write` makes.  Several writers may hold the room at once, and the
cluster merges their records into one order.  That is what a chat room needs:
alice and bob both write, and every member reads the same order.  The client
holds the open from then on, and it opens the room again after a lost
connection, so the program opens it once.

`check` ends the run when the client refuses a request.  A refused request
returns an `x2.Refusal`, and a request the client takes returns null.

### Reading the room
<a href="#reading-the-room"></a>

The room's first `Opened` says where the room ends, its eof.  The program keeps
that position as the end of the history, and reads the room from position 0,
following its tail:

```java
if (!opened) {
    opened = true;
    sid = o.sid();
    historyEnd = o.eof();
    x2.FetchFlags flags = new x2.FetchFlags();
    flags.set_acklevel(1);
    check(c, c.fetch(FETCH, sid, 0, Client.TAIL, flags.value));
}
```

Position 0 is the first message, so a member who joins late sees the history.
Each record of the room arrives as `Records`, and the program prints its
messages:

```java
for (Message m : r.messages(sid)) {
    String text = new String(m.data(), StandardCharsets.UTF_8);
    out.println(text);
    ...
}
```

The fetch goes on from where it got to after a lost connection, so each message
prints once.

### Publishing a message
<a href="#publishing-a-message"></a>

Each line joins `unsent`, and the program publishes what is unsent at `next`,
the seqno its next message goes at:

```java
x2.Refusal r = c.publish(sid, next, Client.raw(unsent.peek().getBytes(StandardCharsets.UTF_8)));
if (r == null) {
    pending.add(unsent.poll());
    next++;
}
```

A message the client took joins `pending` until it comes back on the room.
While the connection is down, the client refuses the publish as
`why_not_open`, and the message waits in `unsent`.

Every `Opened` sets `next` to the eof it reports, the first and the one that
follows each lost connection.  The messages still pending may or may not have
reached the room before the connection dropped, and the eof counts the other
members' messages as well.  So the program moves them back to `unsent` and
publishes them again from the eof.  A message that did reach the room shows
twice, which a chat room can live with.

```java
next = o.eof();
while (!pending.isEmpty()) {
    unsent.addFirst(pending.pollLast());
}
publish(c);
```

The client hands the program the reopen's `Opened` before it takes another
line, so a message never goes out at a seqno from before the reopen.

### Leaving
<a href="#leaving"></a>

When the input ends, the program waits until its own messages have come back
on the room.  Without that wait it could exit before printing them, and its
output would depend on timing.

Each message the room delivers is compared with the oldest pending one, and a
match takes it off.  Only messages at or past `historyEnd` count.  Everything
below it is history: bob may have said `hi` yesterday, and that message is not
the `hi` he just sent.

```java
if (Long.compareUnsigned(m.seq, historyEnd) >= 0 && text.equals(pending.peek())) {
    pending.poll();
}
```

Once the input has ended and every message has come back, the program calls
`c.leave()`.  The client hangs up, and `Loop.run` returns.  A gateway that
ends the program's write role arrives as `WriteEnd`, and the program ends the
run with `c.fail`, which makes `Loop.run` throw.

### Next
<a href="#next"></a>

The same chat room exists in [Go](/txt/x2sdk/tutorials/chat-go.md),
[Rust](/txt/x2sdk/tutorials/chat-rs.md),
[Python](/txt/x2sdk/tutorials/chat_py.md) and
[TypeScript](/txt/x2sdk/tutorials/chat-ts.md), and the programs can share a
room.  [The Java reference](/txt/x2sdk/reference/java.md) lists every call and
event, and the comments in `java/x2` document each one.
