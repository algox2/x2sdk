## samp_usdedit - Sample factory twin on X2: carts that edit one USD stage
<a href="#samp_usdedit"></a>

Three carts fetch boxes from the racks and the floor of a warehouse and put them
on a conveyor, and every browser that opens the demo watches them move.  Each
cart is a program of its own that edits one shared USD stage, and X2 carries the
edits.  A visitor drags a box off a rack with the mouse, and the box falls where
it is let go.  A box on the conveyor rides out through the north door, and an
earthquake shakes boxes off the shelves.  A timeline under
the scene drags back through the history, so the page shows where every cart
and box stood at any moment since the demo began.  It is an SDK sample, an
application built on X2 rather than a part of the platform, and it lives in
`py/samp_usdedit` and `ts/samp_usdedit`.

### How it works
<a href="#how-it-works"></a>

Two carts publish their positions at the same moment.  A relay that forwards
each update may deliver them to two browsers in two orders, and the browsers
then disagree about the floor.  In this demo every browser applies the edits in
one order, and so does the timeline of every browser.

An `Sdf.Layer` is a key-value store.  It maps a spec path such as
`/factory/cart_1` to a spec, and each spec holds named fields.  Composition is
a pure function of the layer stack.  So every process that applies the same
edits in the same order composes the same stage.  Each edit is an event that a
writer publishes, and X2 gives the events of every writer one order.

| USD                   | X2 |
| --------------------- | --- |
| shared editable layer | the edit events that name it |
| a stage's layer stack | those layers, strongest first, over the base file |
| (spec path, field)    | an event's key |
| field value           | an event's value |
| `UsdEditTarget`       | the layer an event names |
| one editor            | one append stream, `/public/samp_usdedit/in/<writer>`, or a lane of `in/web` |
| published asset layer | a read-only file, outside X2 |

- An event is JSON: `{writer, n, author, layer, key, value}`.  `writer` names
  the editor, and `n` counts the writer's events from 0.
- A key is `<spec path>{<field>}`, such as
  `/factory/cart_1.xformOp:translate{default}`.  A list-op item and a time
  sample append `[<item>]`.
- A value is JSON: `{type, v}`, where `type` is a USD value type name such as
  `double3`.  A value of `null` clears the field, and a `null` value of
  `<path>{__spec__}` removes the prim's spec from the layer.

The stage stacks three shared layers, `layout`, `look` and `light`, over the
factory file.  The carts edit `layout`.

### Processes and streams
<a href="#processes-and-streams"></a>

```
 userproc alice, bob, carol    userproc env          every browser, a lane each
 py/samp_usdedit/cart.py       py/samp_usdedit/      ts/samp_usdedit
       |                       env.py                      |
       v                           v                       v
 /public/samp_usdedit/in/<writer>, an append stream per cart and one for env,
 and in/web, which the browsers share; each embedded in partition /sys/txn/part-1,
 isolated with -topo_opts:isolpart:1
                         |
                         v  one read of those streams, in the partition's order
 composer userproc, -t:native-api      py/samp_usdedit/compose.py, with pyx2 and pxr
   applies each event to its layer and recomposes the stage
                         |
                         v
 /public/samp_usdedit/view, keyed by USD path
                         |
                         v
 every browser draws the view, and keeps its records for the timeline;
 env and the carts read it too
```

| stream                             | written by              | read by                        | keyed |
| ---------------------------------- | ----------------------- | ------------------------------ | ----- |
| `/public/samp_usdedit/in/<writer>` | one cart, or env        | composer                       | no |
| `/public/samp_usdedit/in/web`      | every page, a lane each | composer                       | no |
| `/public/samp_usdedit/in/quake`    | `demo.sh quake`         | composer                       | no |
| `/public/samp_usdedit/view`        | composer                | browsers, env, carts           | yes |
| `/public/samp_usdedit/state`       | composer                | composer, browsers, env, carts | no |

- The carts, env and the composer run as root userprocs.  The directory's
  ACL lets root alone write or create under `/public/samp_usdedit`, and lets
  anyone read.  `in/web` is the one exception: anyone writes it, so a page that
  nobody signed in to still drags boxes.
- Any principal may write `in/web`.  So the composer skips an event over 32 KB
  or one whose path runs deeper than 16 prims, and it takes only a checkpoint
  whose layers load back.

- The partition holds every record of the streams embedded in it, interleaved in
  the order the partition appender took them.  The composer reads its six input
  streams in that order, and each event names its own layer and writer.
- A cart makes its stream with `path <stream> -create -parent:/sys/txn/part-1`
  the first time it runs, and opens it `append`, so the gateway places each
  event at the position the cart numbered it with
  ([idempotency.md](/txt/x2/idempotency.md#isolating-a-partition-for-fan-in)).

The view holds one row per USD path, keyed by the path, with the value that the
path composes to as `v`.  A component's prim path says that the component
exists.  A property path holds an xformOp, the `xformOpOrder` or the
`visibility` of a component or of a prim above it.  So a cart's move publishes
the rows of the attributes it changed, and no others.  A row also carries
`edit`, the id `<writer>-<n>` of the event that moved it.

The composer is a checkpointing reader of pyx2
([checkpoint.md](/txt/x2/checkpoint.md)).  Every 10 seconds of sequencing time,
it takes a checkpoint.  It writes a snapshot to `/public/samp_usdedit/state`, and
X2 points the cut `/cut/samp_usdedit` at the snapshot and at the position each
input stream was read to.  The snapshot holds the USD text of the shared layers
and the rows of the view.  Its JSON goes as records of up to 60 KB each, between
the x2.SnapBegMsg that names the view position it accounts for and an
x2.SnapEndMsg.  A composer that starts loads the snapshot the cut names and reads
its inputs from the cut.  Every row it publishes lands at the view position it
took the first time, and X2 drops a row at a position the view already holds.
So a restarted composer repeats nothing, and x2sup restarts a composer that
dies.  The composer's first start, with no cut yet, reads its inputs from their
start into an empty view.

### The warehouse and its carts
<a href="#the-warehouse-and-its-carts"></a>

`factory.py` writes the warehouse as `factory.usda`, Z-up and in meters.  Every
part is a component built from box meshes:

- seven rows of three-level pallet racks, stocked with about 250 boxes and totes, in the
  west half;
- three packing tables beside a conveyor along the east side;
- pallets stacked with boxes in the receiving corner;
- a staging area of pallets behind hazard bollards, with a parked forklift;
- walls with dock doors along the north and west sides;
- three carts, each with a dock of its own beside the conveyor;
- a component of its own for every box, about 300 in all, so anyone may move any
  box that no cart carries;
- a conveyor that runs north along the east wall and out through an open dock door.

`export.py` writes the meshes once for the browser, as one geometry pack and a
manifest of each component's meshes.  Only transforms travel through X2.

A pick slot is a place where a cart can reach a box.  Every box on a shelf that
faces an aisle has one, at any height, and so do the boxes on packing table 3.
A cart fetches a box from its slot, carries it to the cart's dock and slides it
onto the belt.  The belt carries the box out through the door, where it hides
until a reset.  So the carts empty the warehouse, and `reset` stocks it again.

env gives the carts their tasks once a second (`dispatch.py`):

- A box that lies on the floor, as one a visitor dropped or an earthquake shook
  off a shelf, comes first.  The cart docks facing it from one of sixteen
  directions, up to 0.8 m back, and the box slides across the gap onto the deck.
  The cart's body keeps clear of the fixed parts and the other boxes on the floor
  all along the straight line it drives in on.  It turns where the line leaves
  the narrow places, so a cart backs out of a gap between two rack rows.  Of a
  box's slots, the dispatch takes one whose start a cart reaches, so the carts
  take a pile apart from its edge.
- Then a box that stands at its pick slot, which nobody holds and no task
  names.
- Each idle cart takes the box nearest to it, by the meters it drives around the
  boxes on the floor, and the nearest pair of a cart and a box goes first.
- A box goes only to a cart that a way leads from.  A cart that stands where it
  may not turn, as in a gap between two rack rows, counts from where it backs
  out to.
- A cart that carries nothing and stands still with its task for 10 seconds
  quits the task.  For a minute it gets any box but that one, and another cart
  may take that box.

`grid.py` cuts the floor into cells of 25 cm.  A cell is blocked when a cart
standing there would touch a fixed part while it turns on the spot.  A cart
plans each drive over the free cells, around the parked carts and the boxes on
the floor, and drives a few straight legs.  The `map` button shows the free
cells on the floor, hidden when the page opens, and an edge turns red under a cart or a box.

- A cart times its plan against the runs of the other carts, which each cart
  publishes as its `x2:run`, and waits before a leg that would come too close.
  A run yields to every run that started before it, so two carts never wait for
  each other.
- A box that lands in a driving cart's way makes the cart plan again from where
  it stands.
- A cart's pose is a pure function of its run and the wall clock.  So a cart
  that restarts reads its run from the view and goes on.
- `-hz:` times a second, 30 by default, the cart publishes each translate and
  orient of itself and of the box it carries that moved.  A cart at rest
  publishes nothing.
- The carts drive at 1.2, 1.5 and 1.8 meters a second, as `factory.py` sets.

### Editing a box
<a href="#editing-a-box"></a>

Alice's cart reaches for a box at the moment a visitor grabs the same box with
the mouse.  Both publish moves of it, the composer applies both, and the box
jumps between the cart's deck and the pointer.  A second visitor who grabs it
too makes three.

Each box needs one writer that may move it at a time, and the choice has to
come out the same in every process that reads the edits.  The composer reads
every writer's events in one order, so it decides.

A box names the writer that holds it in its `x2:owner` attribute, and every box
starts free.

- The composer skips an edit of a box by any writer other than the one the box
  names.
- A writer claims a box that names nobody by setting `x2:owner` to its own name,
  and frees it by deleting the attribute.  Of two claims, the first one the
  partition took holds the box.
- The view carries each box's `x2:owner` as a row, so every page knows who
  holds which box, and so does the timeline.
- A claim lapses once its holder made no edit of the box for 5 seconds, by the
  times X2 sequenced the edits, so every replay decides alike.  A page that
  holds a box sends its place again every second, so the claim of an open tab
  holds.  When a tab closes while it holds a box, env frees the box once
  the claim lapsed, and the box falls.

A cart claims its task's box when it slides the box onto its deck, and frees it
on the belt.  A visitor who takes the box first, or moves it, makes the cart
drop the task, and env gives the cart another one.

Click a box that nobody holds to select it.  The page claims the box, and a
gizmo stands on it.

- Drag an arrow of the gizmo to move the box along an axis, or a square to move
  it in a plane.  The page publishes the box's place up to 30 times a second.
- Press R to switch the gizmo to rings, and drag a ring to turn the box about
  that axis.  Press R again to move it.
- A selected box stays where the gizmo leaves it, in the air too.
- Click empty space or a part that is no box to clear the selection.  The page
  frees the box, and env drops it onto what is under it.  A click on
  another free box selects that one.

The page edits as the user that x2ui signed the tab in as.  It signs its own
connection in with the token x2ui keeps for the tab, so the gateway names the
user.  The token goes only to the gateway at `/.well-known/x2` on the page's
own origin, and only after that gateway's connect answer names the cluster
that `/api/v1/uiconfig` there marks as served, which x2ui stores the token
under.  When the two names differ, the page edits as a guest and its panel
says why.  A page that `?gw=` points at a gateway signs in as anon.
Opened outside x2ui, the page edits as `?name=`, or as a guest.  A page
edits only while it is live, and it writes through a lane of its own on
`in/web`.

`env.py`, the environment, runs as the writer `env`.  It simulates every box as
a rigid body in [MuJoCo](https://mujoco.org), with a mass by its size, and
publishes where each box that moved stands, 30 times a second:

- A box that nobody holds falls, slides and tips as gravity, friction and the
  boxes around it push it.  A box mostly over a shelf's edge tips off, and a
  stack whose bottom box goes falls onto what is under it.
- A box that a page or a cart holds stays where its holder puts it, and pushes
  the free boxes it meets.
- The belt moves north at 0.6 meters a second and carries what lies on it,
  stacked boxes included.  Once a box's middle passes the door it hides.

Every part that moves turns by its `orient` alone.  A cart's orient turns it
about z by its heading, and env publishes a box's whole turn.  A cart that picks a
box up stands it upright.  A box sleeps once it rests, and wakes
when a moving box touches it, or when a row moves it or a box near it.  So a
tick costs what the moving boxes cost, whatever the number of boxes.  env reads
the view to learn where each box stands and who holds it.  A restarted env
starts from the composer's newest snapshot and the view after it, with every box
at rest.

The panel's `reset` button puts the warehouse back as the factory built it:
every box at its home, free and showing, every cart at home with no task, and
the ground at rest.

### The earthquake
<a href="#the-earthquake"></a>

The `earthquake` button shakes the warehouse at the force its slider sets, from
0.2 to 1.5 g, and a second click stops it.  The page publishes the force as the
row `/factory/floor.x2:quake`, so every page and env see the same earthquake.

- env shakes the ground with a sum of sines between 0.55 and 2.3 Hz, on the
  simulation's own clock.  At 1.5 g about a quarter of the shelf boxes fall in
  8 s, and at 0.5 g none fall.
- Every page shakes its camera by 20 cm a g while the row stands.
- A reset ends the earthquake.
- `demo.sh quake -force:0.9 -sec:6` shakes the warehouse from a shell for 6
  seconds and then stops it.  At 0.9 g for 6 s dozens of boxes fall.

The boxes that fall become work for the carts.  A cart that the fallen boxes
wall in stays where it stands until a reset or a visitor frees it.

### Adding and deleting carts
<a href="#adding-and-deleting-carts"></a>

Each cart is a native-api userproc named after its writer, so `userproc %`
lists the carts, and x2sup restarts one that dies.  `demo.sh carts` sets which
carts run and how often each publishes:

```bash
py/samp_usdedit/demo.sh carts -hz:60 alice bob carol    # run all three at 60 Hz
py/samp_usdedit/demo.sh carts alice bob                 # delete carol; the others keep 60
```

- `carts` acts on the instance that `$X2INITDIR` names, so it works in a node
  shell of x2ui.  It creates each cart it names that is missing, re-creates one that runs at
  another rate, and deletes each cart it leaves out.
- Without `-hz`, a running cart keeps its rate, and a new one publishes 30
  times a second.
- A cart shows itself and its boxes when it starts.  A cart that SIGTERM stops
  hides itself and the box it holds, so a deleted cart leaves the warehouse.

### The timeline
<a href="#the-timeline"></a>

A page that opens a view with hours of history would spend minutes reading it,
and its tab would grow without end as it kept every record.  So a browser keeps
a window of the newest 10 minutes, or `?window=<seconds>`.

The browser opens at the composer's newest snapshot.  It shows the snapshot's
rows, then reads the view from the snapshot's view position, and keeps each
record in a log with the row it set and the row it replaced.  The scene shows a prefix of the log.  Moving forward applies the next
record's row, and moving back applies the row that a record replaced.  So any
moment of the window is a position in the log, and the page moves there one
record at a time.  Once the log holds a tenth of a window more than the window,
the page drops its oldest records, and the picture at the log's front is the one
they left.  A page reads the view from its first record when `/state` holds no
snapshot.

Every record that a reader receives carries the time X2 sequenced it.  The
slider spans the window by that time, up to the newest record.  A drag to a time
before the log's oldest record loads the newest snapshot sequenced at or before
it, and the view from that snapshot joins the log ahead of its oldest record.

- Drag the slider to show the warehouse as it stood then.  The picture plays on
  from there at the speed of the clock, a fixed time behind the carts, and
  waits while you hold the slider's thumb.
- `pause` holds the picture at its time, and `play` lets it move on again.
- `live` shows the newest record again, and follows the carts.

A page that opens late reads the same records within its window, so its
timeline holds the same history there as a page that watched it happen.

### The overlay
<a href="#the-overlay"></a>

A box around a cart names the writer that moves it, such as `alice`.  The page
reads the name from the rows it shows: each row carries the edit id of the
event that set it, and the id begins with the writer's name.  A writer's box
holds every visible component whose translate it set within half a second of
its newest move, so a cart and the box on its deck share one box.  A box stays in
the writer's box only while the writer holds it, so a box that a visitor let go
loses the visitor's name.  The moves
of `env` name no writer, since env moves what nobody holds.  A deleted cart
hides its parts, so its writer's box goes with them.  The overlay follows the
timeline, so in the history it names the writer of what the picture shows then.

Each writer takes a color of a palette by a hash of its name, so every page
gives a writer the same color.

### Running it
<a href="#running-it"></a>

Run the demo with `demo.sh` from the top of the tree:

```bash
py/samp_usdedit/demo.sh start                  # then open http://127.0.0.1:5180/
py/samp_usdedit/demo.sh status
py/samp_usdedit/demo.sh carts -hz:60 alice bob    # carol leaves, the others publish 60 a second
py/samp_usdedit/demo.sh stop                   # the page and the instance, and the carts with it
py/samp_usdedit/demo.sh start -fg              # all of it in one command, until Ctrl-C
```

| command  | what it does |
| -------- | ------------ |
| `start`  | sets up what is missing, and starts the instance, the composer, env, the carts and the page |
| `carts`  | sets up what is missing, runs the carts it names, and deletes the others |
| `stop`   | stops the page and the instance, whose userprocs the carts are |
| `status` | says what runs |
| `wipe`   | stops, and deletes the instance, so the next `start` makes a fresh one |

| flag     | default | what it sets |
| -------- | ------- | ------------ |
| `-port:` | 5180    | the page's port |
| `-hz:`   | 30      | the rate of the carts that `start` or `carts` runs; without it a running cart keeps its own |
| `-ckpt:` | 10      | seconds between the composer's checkpoints, 0 for none; without it a running composer keeps its own |
| `-fg`    |         | stays in the foreground |

- The first `start` installs usd-core under `temp/samp_usdedit/pylib`, writes
  and exports the factory, builds the page, and makes the streams and the
  composer.  It needs a build of pyx2.
- `start` keeps its instance in `temp/samp_usdedit/x2sup`, so a `start` after a
  `stop` goes on with the history it had.
- `carts` acts on the instance that `$X2INITDIR` names, else the one that
  `temp/x2dir` points at.  It builds the page and makes the streams and the
  composer there when they are missing, so it also runs the demo on a cluster
  that `bin/x2sup -i -temp -ui` started.
- The composer and the carts log to the supervisor's log,
  `temp/samp_usdedit/x2sup/dev3.x2sup-0-0.log`.  The page's log and pid file are in
  `temp/samp_usdedit/run`.

The steps below are what `demo.sh start` does, one by one:

```bash
python3 -m pip install --target temp/samp_usdedit/pylib usd-core mujoco
export X2INITDIR=temp/samp_usdedit/x2sup PYTHONPATH=build/release/so:py:py/samp_usdedit:temp/samp_usdedit/pylib
SCENE=temp/samp_usdedit/factory/factory.usda
python3 -s py/samp_usdedit/factory.py -out:$SCENE
python3 -s py/samp_usdedit/export.py -base:$SCENE -out:temp/samp_usdedit/web
python3 -s py/samp_usdedit/grid.py -out:temp/samp_usdedit/web
(cd ts/samp_usdedit && pnpm install && pnpm build)
x2sup -temp -daemon -proc:dev3.x2sup-0-0 -initdir:$X2INITDIR -topo_opts:isolpart:1
x2cli -r <<EOF
path /public/samp_usdedit/in -create -t:dir -p
acl /public/samp_usdedit -addperm:all:-wc
acl /public/samp_usdedit -addperm:root:+rwc
path /public/samp_usdedit/view -create -keyed
path /public/samp_usdedit/state -create
path /public/samp_usdedit/in/web -create -parent:/sys/txn/part-1
acl /public/samp_usdedit/in/web -addperm:all:+w
userproc usdcompose -create -t:native-api -maxrestart:100 -cmd:'python3 -s -u py/samp_usdedit/compose.py -base:$SCENE -ckpt_sec:10'
userproc env -create -t:native-api -maxrestart:100 -cmd:'python3 -s -u py/samp_usdedit/env.py'
EOF
py/samp_usdedit/demo.sh carts alice bob carol
(cd ts/samp_usdedit && USDEDIT_GW=http://$(x2cfg -gw:http-0) node_modules/.bin/vite)
```

The composer logs `samp_usdedit.compose  ready` to the supervisor's log once it
connects, and `checkpoint_load` when it starts from a snapshot.  Every 5
seconds of sequencing time it logs `follow` with the events it applied, the
events it refused and the rows it published.

The dev server proxies the gateway's WebSocket at `/.well-known/x2`, so a
browser on another machine needs port 5180 alone, as in
`ssh -L 5180:127.0.0.1:5180 <host>`.  `$USDEDIT_GW` names the gateway, and
`demo.sh` sets it to the gateway of its instance, which `x2cfg -gw:http-0`
prints.  `$USDEDIT_WEB` names another geometry directory than
`temp/samp_usdedit/web`.  The panel's `state` line says which stage the page has
reached, and an error that stops the page shows below it.  A page that opens
before `demo.sh` made the streams waits for them and then goes live.  The panel at the
right counts the rows each cart moved in the last second.

x2ui shows the demo as its Digital twins dashboard, which draws the page that
`pnpm build` wrote beside the carts' userprocs and streams, and plays the
`demo.sh carts` steps.  Start it with
`bin/x2sup -i -temp -ui`, and the dashboard's first step sets the demo up on that
cluster.  Its partition 1 is not isolated there, so it also carries other streams,
which the composer skips.

| tool            | does |
| --------------- | ---- |
| `factory.py`    | writes the factory, and holds its floor plan |
| `cart.py`       | runs one cart |
| `env.py`        | simulates the boxes nobody holds, and the belt |
| `dispatch.py`   | gives the carts their tasks, run by env |
| `grid.py`       | plans a cart's drive, and writes the floor map the page draws |
| `export.py`     | writes the meshes for the browser |
| `pnpm check`    | drives headless browsers through the timeline, in `ts/samp_usdedit` |
| `test_stage.py` | tests the events, the stage, the composer, the owner rule, the carts, the dispatch and env |

- `pnpm check` needs the demo running, and Chrome at `/usr/bin/google-chrome` or
  `$CHROME`.
- `demo.sh start` installs `usd-core` and `mujoco` into `temp/samp_usdedit/pylib`
  when Python lacks them.  By hand, run
  `python3 -m pip install --target temp/samp_usdedit/pylib usd-core mujoco`.
- Run the unit tests with the `PYTHONPATH` above, as
  `python3 -s -m unittest discover -s py/samp_usdedit -p 'test_*.py'`.

### Not implemented
<a href="#not-implemented"></a>

- a node-loss scene; nothing in the demo takes a node down or checks the carts
  through the forced election;
- a bound on the view's history: the view keeps every record, and a page keeps
  its window alone.  The cut holds the composer's inputs from where it last
  checkpointed, and retention frees the view by its budget alone;
- materials, textures and lights in the viewer, which draws each mesh in one
  display color;
- a check of which stream an event came from, since a partition record names
  the partition alone.  So a page may claim a box in any name, a cart's
  included, and move it as that writer;
- CI coverage, since CI has neither `usd-core` nor `mujoco`, and `abt_ts` builds
  neither package;
- carts in the simulation: a cart's chassis pushes no box, so a box that lands
  on a cart stands in it.

### Caveats
<a href="#caveats"></a>

- Only a userproc reads `/sys/txn/part-1`, so the composer runs as a userproc.
- A resting box sinks about 0.2 mm into what it rests on, since MuJoCo's
  contacts are soft, and env publishes a move of 1 mm or 0.5 degrees and more.
- A cart publishes a part when it moves, and the page draws it where its newest
  row puts it, so a part hops `-hz:` times a second while it moves.
