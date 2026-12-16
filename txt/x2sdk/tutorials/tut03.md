---
order: 3
---

## Your first client
<a href="#your-first-client"></a>

In [Tutorial 2](/txt/x2sdk/tutorials/tut02.md) you made a stream and wrote and
read it from the shell.  In this tutorial a program of your own does the same:
it connects to X2, writes one message to a stream, and reads the whole stream
back.  The program is
[ts/x2cli/examples/hello.ts](/ts/x2cli/examples/hello.ts), in TypeScript,
because the TypeScript client has the shortest way to write it.  The
[chat room tutorials](/txt/x2sdk/getting-started.md#tutorials) that come next
build a longer program in Go, Rust, Python, TypeScript and Java.

### Before you start
<a href="#before-you-start"></a>

You need Node 24 or newer and pnpm, and a local X2 started as
[Tutorial 1](/txt/x2sdk/tutorials/tut01.md) starts one.  Ubuntu's `nodejs`
package is older, so take Node from [nodejs.org](https://nodejs.org) and pnpm
with `npm install -g pnpm`, or run `sudo bin/x2sdk-prereq`, which installs every
toolchain of the SDK.

From the top directory, where the tools of the SDK run, ask the cluster for its
gateway's address, since a program dials the gateway by address:

```
$ X2GW=$(x2cfg -gw)
$ echo $X2GW
127.0.0.1:16001
```

Install the client's packages once, in `ts/x2cli`:

```
$ cd ts/x2cli
$ pnpm install
```

### Running it
<a href="#running-it"></a>

Run the program from `ts/x2cli` with `tsx`, which runs TypeScript directly:

```
$ pnpm exec tsx examples/hello.ts --gw $X2GW --msg 'hello from TypeScript'
hello from TypeScript
```

Run it again.  The second message goes after the first, and the read prints
both:

```
$ pnpm exec tsx examples/hello.ts --gw $X2GW --msg 'hello again'
hello from TypeScript
hello again
```

The stream is an ordinary one, so the tools of Tutorial 2 see it too.  From
the top directory, `x2read /public/hello@0..eof` prints the same two lines.

### Connecting
<a href="#connecting"></a>

`main` makes a `Client` for the gateway and starts it:

```typescript
const client = new Client({ gw, token: values.token, maxRetry: 0 });
client.on((ev) => {
  if (ev.kind === 'ended' && ev.reason !== x2.ReasonEnum.Success) {
    console.error(`hello: the client ended, reason ${x2.ReasonEnum[ev.reason] ?? ev.reason}${ev.error ? ': ' + ev.error : ''}`);
    process.exit(1);
  }
});
client.start();
```

The client tells the program what happens through events, and `client.on`
registers a listener for them.  This listener handles one event: `ended`, which
says the client stopped for good, for example because no gateway answered.
`maxRetry: 0` makes the client try each gateway once.  A long-running program
leaves it out, and the client then dials again for as long as it takes.

With no token the program logs in as `anon`, which may create and write
streams under `/public`.

### Creating the stream
<a href="#creating-the-stream"></a>

The rest of the program is one `async` function.  It waits for the `authok`
event, which says the gateway accepted the login, and creates the stream:

```typescript
await client.next((ev) => ev.kind === 'authok');
const admin = new Admin(client);
await admin.createStream(stream);
admin.close();
```

`Admin` sends cluster commands over the client, the same commands that you
typed into `x2cli` in Tutorial 2.  A create of a stream that already exists
succeeds, so the program creates its stream every time it starts.

### Writing a message
<a href="#writing-a-message"></a>

```typescript
const writer = await openWriter(client, stream);
await writer.publish([RawRecord(msg)]);
const eof = await writer.sync();
writer.close();
```

`openWriter` opens the stream for writing and returns a `Writer`.  The gateway
answers an open with the position where the stream ends, and the `Writer`
keeps that position and publishes each record at the next one.  `RawRecord`
wraps text or bytes as a record with no schema.

`publish` returns once the record has gone to the gateway.  `sync` returns
once the cluster has given the record its place in the stream, and its result
is the position where the stream now ends.

### Reading the stream
<a href="#reading-the-stream"></a>

```typescript
const reader = new Reader(client, stream, () => [0n, eof]);
for (let m = await reader.next(); m !== null; m = await reader.next()) {
  console.log(RawText(m.payload) ?? `<${m.payload.length} bytes>`);
}
```

A `Reader` reads a range of positions.  This one reads from position 0 up to
the end that `sync` returned, so it reads every record up to and including the
one the program just wrote.  `next` returns the next message, and `null` once
the range is read.  A range that ends at `TAIL` never ends: the reader then
follows the stream and returns each new message as it arrives, which is how
the chat room tutorials read.

When the function returns, `main` calls `client.leave()`, which closes the
connection, and the program exits.

### What can go wrong
<a href="#what-can-go-wrong"></a>

Give the program an address where no gateway listens, and the client ends
after one try:

```
$ pnpm exec tsx examples/hello.ts --gw 127.0.0.1:1
hello: the client ended, reason Gateway_unreachable: Connection refused
```

Name a stream that `anon` may not create, and the cluster refuses the command.
`createStream` rejects with the cluster's error text, and the program prints
it:

```
$ pnpm exec tsx examples/hello.ts --gw $X2GW --stream /sys/hello
hello: x2 client: path /sys/hello -create: status 401: path: permission denied: /sys
```

### Where to go next
<a href="#where-to-go-next"></a>

- The `Writer` and the `Reader` are helpers on top of the `Client`.  The
  [TypeScript reference](/txt/x2sdk/reference/ts.md) describes both layers, and
  [How X2 clients are built](/txt/x2sdk/README.md#apps-on-x2) explains why
  every language has the same lower layer.
- The chat room tutorials build a program that reads and writes at the same
  time and survives a lost connection:
  [Go](/txt/x2sdk/tutorials/chat-go.md),
  [Rust](/txt/x2sdk/tutorials/chat-rs.md),
  [Python](/txt/x2sdk/tutorials/chat_py.md),
  [TypeScript](/txt/x2sdk/tutorials/chat-ts.md) and
  [Java](/txt/x2sdk/tutorials/chat-java.md).
- [Tutorial 4](/txt/x2sdk/tutorials/tut04.md) runs a reader inside the cluster
  and has it resume from a checkpoint.
