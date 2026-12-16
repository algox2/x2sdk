---
icon: compass
---

## Getting started
<a href="#getting-started"></a>

These pages take you from nothing to a program of your own.  Each tutorial is
a short session: you type the commands and see their output.  Each one builds
on the one before it, so start at the top if X2 is new to you.  The samples
after them are complete apps to copy from.  A sample marked planned is a
design, not yet built.

### Tutorials
<a href="#tutorials"></a>

Start with these four, in order:

```cards
- title: "1. A local X2"
  href: /txt/x2sdk/tutorials/tut01.md
  icon: terminal
  text: Start a one-node X2 on your machine, see what runs in it, and stop it.
- title: "2. Writing and reading a stream"
  href: /txt/x2sdk/tutorials/tut02.md
  icon: arrows-opposite-direction-x
  text: Create streams, write to them and read them back from the shell.
- title: "3. Your first client"
  href: /txt/x2sdk/tutorials/tut03.md
  icon: code
  text: Write one message and read the stream back from a short TypeScript program.
- title: "4. A reader that survives a restart"
  href: /txt/x2sdk/tutorials/tut04.md
  icon: arrow-rotate-clockwise
  text: Run a reader in the cluster, and have it resume from its checkpoint.
```

Then go on in your language:

- A chat room, the same program in each language, that follows a stream and
  publishes what you type: [Go](/txt/x2sdk/tutorials/chat-go.md),
  [Rust](/txt/x2sdk/tutorials/chat-rs.md),
  [Python](/txt/x2sdk/tutorials/chat_py.md),
  [TypeScript](/txt/x2sdk/tutorials/chat-ts.md) and
  [Java](/txt/x2sdk/tutorials/chat-java.md)
- [A checkpointing userproc in Rust](/txt/x2sdk/tutorials/ckpt-rs.md): read the source
  of a checkpointing reader, about 80 lines, and run it in the cluster.
- Typed records: register a schema, publish records that carry it, and read
  them back as typed values: [Go](/txt/x2sdk/tutorials/schema-go.md),
  [Rust](/txt/x2sdk/tutorials/schema-rs.md),
  [Python](/txt/x2sdk/tutorials/schema_py.md),
  [TypeScript](/txt/x2sdk/tutorials/schema-ts.md) and
  [Java](/txt/x2sdk/tutorials/schema-java.md)

### Samples
<a href="#samples"></a>

The following samples are complete applications that use X2's userprocs to process data.  Most of them are written in C++ with the [OpenACR framework](/txt/x2sdk/advanced/openacr.md).  Today C++ has the best support for the checkpointing that is core to many of these samples.  Support in the other language SDKs is in progress; the [support matrix](/txt/x2sdk/reference/languages.md) has the details.  [A checkpointing userproc in Rust](/txt/x2sdk/tutorials/ckpt-rs.md) is a simple example of writing a userproc with checkpointing.

We know C++ can seem daunting, especially with a framework like OpenACR.  OpenACR is well suited to being written by coding agents, and it has extensive testing tools that take away much of the traditional risk of C++ code.  The [introduction to OpenACR](/txt/x2sdk/advanced/openacr.md#written-by-agents-checked-by-tests) explains how.

Pick the sample closest to your problem, copy it, and make it your own. Each has a walk-through that follows a record through the code and names the X2 feature each part uses.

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

### Advanced: OpenACR
<a href="#advanced-openacr"></a>

X2 is built on OpenACR, a framework that describes a program's state as a
database and generates the C++ around it.  You never need it to use X2.  Read
these when you want to know how X2 and its samples are written, or to write
C++ programs the same way.

- [OpenACR: the framework under X2](/txt/x2sdk/advanced/openacr.md): the model from
  first principles, the tools, and when it is worth using.
- [A client in C++ with OpenACR](/txt/x2sdk/advanced/openacr-client.md): the program
  of Tutorial 3 again, as an OpenACR target.
- [Making your own program from a sample](/txt/x2sdk/advanced/openacr.md#making-your-own-program-from-a-sample):
  the commands that copy a sample into a target of your own.

When you have read the tutorials, [Guides](/txt/x2sdk/guides.md) cover single
jobs, and [How X2 works](/txt/x2sdk/how-x2-works.md) explains the system
underneath.
