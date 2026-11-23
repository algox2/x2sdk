## Getting started
<a href="#getting-started"></a>

These pages take you from nothing to a program of your own.  Each tutorial is
a short session: you type the commands and see their output.  Each one builds
on the one before it, so start at the top if X2 is new to you.  The samples
after them are complete apps to copy from.  A sample marked planned is a
design, not yet built.

### Tutorials
<a href="#tutorials"></a>

- [A local X2](/txt/x2sdk/tutorials/tut01.md): start a one-node X2 on your machine, see
  what runs in it, and stop it.
- [Writing and reading a stream](/txt/x2sdk/tutorials/tut02.md): create streams, write to
  them and read them back from the shell.
- A client in your language: write and read a stream from your own program.
  - [C++](/txt/x2sdk/tutorials/tut03.md)
  - A chat room, the same program in each language, that follows a stream and
    publishes what you type: [Go](/txt/x2sdk/tutorials/chat-go.md),
    [Rust](/txt/x2sdk/tutorials/chat-rs.md),
    [Python](/txt/x2sdk/tutorials/chat_py.md),
    [TypeScript](/txt/x2sdk/tutorials/chat-ts.md) and
    [Java](/txt/x2sdk/tutorials/chat-java.md)
- [A reader that survives a restart](/txt/x2sdk/tutorials/tut04.md): run a reader in the
  cluster, and have it resume from its checkpoint.
- Typed records in your language: register a schema, publish records that carry
  it, and read them back as typed values: [Go](/txt/x2sdk/tutorials/schema-go.md),
  [Rust](/txt/x2sdk/tutorials/schema-rs.md),
  [Python](/txt/x2sdk/tutorials/schema_py.md),
  [TypeScript](/txt/x2sdk/tutorials/schema-ts.md) and
  [Java](/txt/x2sdk/tutorials/schema-java.md)

### Samples
<a href="#samples"></a>

Each sample is a small, complete app that solves a real problem. Pick the one closest to yours, copy it, and make it your own. Each has a walk-through that follows a record through the code and names the X2 feature each part uses.

| sample                                             | what it builds                                                      | state |
| -------------------------------------------------- | ------------------------------------------------------------------- | ----- |
| [samp_agg](/txt/x2sdk/samples/samp_agg.md)         | click counts per page per window of event time                      | runs |
| [samp_rpc](/txt/x2sdk/samples/samp_rpc.md)         | an account service over a request and a reply stream                | runs |
| [samp_cdc](/txt/x2sdk/samples/samp_cdc.md)         | per-customer totals from a Postgres change log, back into Postgres  | runs |
| [samp_fleet](/txt/x2sdk/samples/samp_fleet.md)     | vehicle tracking: MQTT in; Kafka, Redis, Postgres and NATS out      | runs |
| [samp_exch](/txt/x2sdk/samples/samp_exch.md)       | an exchange with fan-in order entry and a hot-hot matcher pair      | runs |
| [samp_vod](/txt/x2sdk/samples/samp_vod.md)         | a video index: clips, moderated chat and polls on the segment clock | runs |
| [samp_tsdb](/txt/x2sdk/samples/samp_tsdb.md)       | a time-series database: one-second bars and rollups to a day        | runs |
| [samp_synth](/txt/x2sdk/samples/samp_synth.md)     | a step sequencer in the browser that every tab shares               | runs |
| [samp_pcaplat](/txt/x2sdk/samples/samp_pcaplat.md) | one-way latency between two hosts, from their packet captures       | planned |

Five smaller programs each show one piece: [samp_geo](/txt/exe/samp_geo/README.md) is samp_fleet's reader, [samp_meng](/txt/exe/samp_meng/README.md) is samp_exch's matcher, [samp_cat](/txt/exe/samp_cat/README.md) copies a stream, [samp_ckpt](/txt/exe/samp_ckpt/README.md) is the smallest checkpointing reader, and [samp_state](/txt/exe/samp_state/README.md) is the same reader with its state in RocksDB ([rocksdb-state.md](/txt/x2/rocksdb-state.md)). A sample's options and the streams it creates are in its tool reference, `txt/exe/<tool>/README.md`.

#### Which sample shows which feature
<a href="#which-sample-shows-which-feature"></a>

| feature                                 | agg | rpc | cdc | fleet | exch | vod | pcaplat | synth |
| --------------------------------------- | --- | --- | --- | ----- | ---- | --- | ------- | ----- |
| native-api userproc                     | ✓   | ✓   | ✓   | ✓     | ✓    | ✓   | ✓       |  |
| checkpoint: a cut and a snapshot        | ✓   | ✓   | ✓   | ✓     | ✓    | ✓   | ✓       |  |
| output that a restart writes again      | ✓   | ✓   | ✓   | ✓     | ✓    | ✓   | ✓       |  |
| a clock taken from the records          | ✓   |     | ✓   | ✓     | ✓    | ✓   | ✓       |  |
| shadow run of a new build               | ✓   |     |     |       |      |     |         |  |
| time markers on a quiet stream          | ✓   |     |     |       |      |     |         |  |
| named session                           |     |     |     | ✓     | ✓    | ✓   |         |  |
| session notification stream             |     |     |     |       | ✓    |     |         |  |
| reserved partition                      |     |     |     |       | ✓    |     |         |  |
| fan-in of many streams into one order   |     |     |     |       | ✓    |     |         |  |
| hot-hot pair on one output              |     |     |     |       | ✓    |     |         |  |
| request and reply over streams          |     | ✓   |     |       |      |     |         |  |
| a client that publishes and reads       |     | ✓   |     |       |      | ✓   |         | ✓ |
| one stream read over several protocols  |     |     |     | ✓     |      |     |         |  |
| change data captured from Postgres      |     |     | ✓   |       |      |     |         |  |
| a change stream that Postgres applies   |     |     | ✓   | ✓     |      |     |         |  |
| keyed rows read by RESP `GET`           |     |     | ✓   | ✓     |      |     |         |  |
| ACL on a stream                         |     |     |     | ✓     |      |     |         |  |
| one application on one node or several  |     |     |     |       | ✓    |     |         |  |
| files synced into streams with x2sync   |     |     |     |       |      |     | ✓       |  |
| several outputs from one checkpoint     |     |     |     |       |      | ✓   |         |  |
| two inputs joined by a stamped position |     |     |     |       |      | ✓   |         |  |
| a dense index read by key range         |     |     |     |       |      | ✓   |         |  |
| gauge metrics from a userproc           |     |     |     |       |      | ✓   |         |  |
| a page in the browser over a WebSocket  |     |     |     |       |      |     |         | ✓ |
| state rebuilt as of an earlier position |     |     |     |       |      |     |         | ✓ |

### Making your own program from a sample
<a href="#making-your-own-program-from-a-sample"></a>

A sample is an ordinary openacr target, so your program starts the way any
target does.  The [first openacr tutorial](/txt/tut/tut01.md) shows each step.

1. Create the target with `acr_ed -create -target:<name> -write`.
2. Link the libraries that the sample links.  `acr targdep:samp_agg.%` lists
   them.  Add a `dev.targdep` row for each with `acr -insert -write`.
3. Give your command line the options that the sample's has.  `acr
   field:command.samp_agg.%` lists them.
4. Copy the sample's state and the messages it formats: its `FDb` fields and
   its `pnew` rows.  `(acr field:samp_agg.FDb.%; acr pnew:samp_agg/%) | sed
   's/samp_agg/<name>/g' | acr -merge -write` copies them.
5. Copy the sample's source file into `cpp/<name>/` and rename its namespace.

A new target reads ssim tuples from the directory that its `-in` names.  A
reader that names its input stream with `-in`, as the samples do, drops that
load with `acr floadtuples:command.<name>.in -del -write`.  Then run `amc`,
and build the program with `abt -target:<name>`.

Each sample's walk-through ends with the changes that turn it into a program of your own.

When you have read the tutorials, [Guides](/txt/x2sdk/guides.md) cover single
jobs, and [How X2 works](/txt/x2sdk/how-x2-works.md) explains the system
underneath.
