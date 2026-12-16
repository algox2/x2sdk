## samp_synth: a step sequencer that every tab shares
<a href="#samp_synth-a-step-sequencer-that-every-tab-shares"></a>
Two people open one drum pattern in two browser tabs, and both click the same
cell at the same moment.  One click turns the cell on and the other turns it
off.  A relay forwards each click to the other tab, and each tab applies the
clicks in the order it hears them.  So the first tab ends with the cell off and
the second with it on, and neither tab knows that the two disagree.

The tabs disagree because each one applies its own order.  Any order works, as
long as every tab applies the same one.  An X2 stream gives one: every reader
of a stream reads its records in the order the stream holds them.

In samp_synth every edit is a record on one stream per room.  Each tab reads the
stream from its first record, and applies every record in stream order, its
own edits among them.  So every tab reaches one pattern, with no server code.
The same log lets any tab rebuild the pattern as of an earlier position.

The page is plain TypeScript on [lib_x2cli](/txt/x2sdk/agents/ts.md), in
`ts/samp_synth`.  The template is the grid, `src/room.ts` and `src/grid.ts`,
about 400 lines.  The audio, `src/audio.ts`, is a module beside it that plays
the pattern, and a copy of the template leaves it out.

### Running it
<a href="#running-it"></a>
Build the tree, then start a local X2
([README](/txt/x2sdk/guides/local.md#starting-a-local-x2)) and the page's dev server:

```bash
export X2INITDIR=temp/synth
x2sup -temp -daemon -proc:dev1.x2sup-0-0 </dev/null
cd ts/samp_synth
pnpm install
pnpm dev
```

The dev server listens on `http://127.0.0.1:5188/` and relays
`/.well-known/x2` to the instance's gateway.  It finds the gateway with
`bin/x2cfg -p`, which reads `X2INITDIR`.  Set `SYNTH_GW=host:port` to relay to
another gateway, and `SYNTH_PORT` to move the server.

Open `http://127.0.0.1:5188/#demo` in two tabs.  The part after `#` names the
room, and its stream is `/public/synth/demo`.  Click a cell in one tab and watch
it turn on in both.  Reload a tab, and the same pattern comes back.  Press the
space bar or the round button to play the pattern, and turn a knob by dragging
it up or down.

Drive two headless pages through the same steps, and compare what they show.
The two pages also click one cell together and set the tempo to two different
values at the same moment, so both pages have to agree on which edit came last.
Then one page publishes a tempo out of range, which both pages skip.  The
check runs Chrome, which the Docker image does not have, so the first line
installs it.  The `pnpm exec playwright install chrome` that the check's error
suggests does not run here, since the package depends on playwright-core only:

```bash
pnpm exec playwright-core install chrome
pnpm check
```

```
room /public/synth/check-1ammzu
ok    each page saw its own edits come back
ok    both pages read one log in one order
ok    each page draws the pattern of the log
ok    both pages hold the tempo of the later tempo edit
pattern ["cell/0/0","cell/0/8","cell/1/4"], tempo 0.7
ok    both pages skip a tempo out of range
ok    both pages take the cell after it
ok    page A waits for no edit after a tempo out of range
ok    a reloaded page reads the same log back
ok    a reloaded page shows the same pattern
ok    a reloaded page holds the same tempo
ok    both pages show one pattern at every position
```

Drop a page's connection to the gateway, and check that its next edit still
reaches the stream.  The check serves a build of the page on port 5189, and
kills and restarts that server under the page:

```bash
pnpm check:reconnect
```

```
room /public/synth/check-eur5hi
ok    the room stays live after a reconnect
ok    the edit after a reconnect reaches the stream
```

Both checks run Chrome through playwright-core, and `--chrome <path>` names
another browser.  Stop the dev server with Ctrl-C, and the instance with
`kill -TERM $(cat $X2INITDIR/dev1.x2sup-0-0.pid)`.

`pnpm build` writes the page to `dist/` as a static bundle with relative URLs.
Any web server can serve it, provided the server relays `/.well-known/x2` on
the same origin to a gateway, as x2ui's nginx does.

### One record per edit
<a href="#one-record-per-edit"></a>
An edit is a RawMsg whose text is a key and a value in JSON:

```
{"k":"cell/3/7","v":1}
{"k":"knob/cutoff","v":0.62}
{"k":"tempo","v":0.5}
```

The room's state is the last value of every key, over the records in stream
order.  A value runs from 0 to 1.  Any tab may write the stream, so the room
skips a record whose value is out of that range, and every tab skips the same
records.  The grid writes `cell/<track>/<step>`, with 1 for on and 0 for off.
The audio module writes `tempo` and `knob/<name>`, each from 0 to 1.  The room
applies every key the same way, so the audio module adds keys with no change to
the room.

### A tab joins the room
<a href="#a-tab-joins-the-room"></a>
The page makes a `Client` that dials its own origin, so one URL serves the dev
server and a production relay:

```ts
this.client = new Client({ gw: SameOriginGw(), hb: true })
```

On its first login the room makes its stream, opens it in lane mode and reads
it from position 0 to the tail:

```ts
await CreatePath(this.client, this.path)
this.#writer = await openWriter(this.client, this.path, 'lane')
const fetch = this.client.read(this.#writer.sid, 0n, TAIL)
```

`CreatePath` sends the command `path /public/synth/<room> -create -p` as a
UGCmdMsg with `client.send()`, and waits for the GUEndRequestMsg that names its
request.  `-p` succeeds when the stream exists, so every tab that joins may
ask, and it makes `/public/synth` too.  The dev server's page signs in as anon,
and in x2ui the page writes as ui; both create under `/public` through the
grants of role `all`, and the error of a refused create quotes the gateway.  When the connection drops before the answer, the room joins again at the
next login.  `openWriter` comes from `lib_x2cli/writer.ts`, and its Writer keeps the
seqno that the tab's next record goes at.

### A click goes out and comes back
<a href="#a-click-goes-out-and-comes-back"></a>
A click publishes the opposite of the cell's value, and remembers the edit as
pending:

```ts
for (const [k, v] of edits) {
  this.pending.set(k, v)
}
this.#writer.publish(edits.map(([k, v]) => EditRecord(k, v)))
```

The grid draws a pending cell in a mid gray, and leaves its value alone.  The
value changes only when the edit comes back on the stream, among every other
tab's edits:

```ts
for (const m of MessagesOf(ev, this.#writer.sid)) {
  this.#apply(EditOf(m.payload, m.pos))
}
```

`#apply` appends the edit to the log and sets its key in the state.  An edit
whose key and value match a pending one is the tab's own, so the pending mark
goes.  Two tabs that click one cell at once both see two edits, in one order,
and both end with the value of the second.

After a lost connection the Writer reopens the stream, and refuses the next
publish with a `ReopenedError` that carries the stream's new end.  The room
publishes the same edits again from there, so a click after a reconnect
reaches the stream.

### The history slider and the fork
<a href="#the-history-slider-and-the-fork"></a>
The log holds every edit the tab has read, with its position on the stream.
The state as of edit n is the last value of each key over the first n edits:

```ts
export function StateAt(log: Edit[], n: number): Map<string, number> {
  const ret = new Map<string, number>()
  for (let i = 0; i < n && i < log.length; i++) {
    ret.set(log[i].k, log[i].v)
  }
  return ret
}
```

Drag the slider to show the pattern as of an earlier edit.  The readout names
the edit's stream position.  The grid refuses clicks until you press the live
button (the double arrow) or drag the slider back to its right end.

Press the fork button to copy the pattern shown into a new room.  The tab makes the new
room's stream and writes one edit per key of that state.  The new room's name
is the old one, cut to 35 characters, with a dash and four random characters
after it.  A fork refuses a
name whose stream holds records already.  It then waits for a
sync, so the stream holds every edit, and opens the new room.  A fork from an
earlier position starts the new room from the pattern as it was then.

Press the reset button to clear the pattern.  The tab publishes an off for
every cell that is on, or that the tab turned on and waits for, in one
publish, so every tab clears.

### The audio module
<a href="#the-audio-module"></a>
`src/audio.ts` reads the pattern from the room's state and plays it.  The grid
and the room never import it.  Delete the line of `src/main.ts` that makes the
Audio, and the page is the template alone.

A lookahead scheduler wakes every 25 ms and schedules on the AudioContext clock
each step that starts within the next 100 ms.  The tracks play a kick, a
snare, a hat and one saw synth at two notes.  The synth runs through a lowpass
filter and a decay envelope.  The scheduler copies the room's state at the
first step of each loop, so an edit takes effect on the next loop in every tab.

The knobs write their keys when the drag ends.  A knob shows the value it sent
until the edit comes back.  The playhead follows the step that sounds.

### What the sample leaves out
<a href="#what-the-sample-leaves-out"></a>
The page keeps the whole log in memory and reads the room from position 0 on
every load, so a room with a long history loads slowly.  A room with a
checkpoint would let a tab start from a snapshot; lib_x2cli in TypeScript has
no checkpoint yet.  The page shows no presence, so a tab learns of another tab
only through its edits.  After a lost connection the Client reconnects and
carries the read on, and the stream path dims until the room reopens.  A
restart of the whole X2 instance ends the read, and the room fails until the
page is reloaded.
