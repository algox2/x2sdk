## Guides
<a href="#guides"></a>

A guide gets one job done.  It assumes you have a local X2 running, as the
first [tutorial](/txt/x2sdk/tutorials/tut01.md) starts one, and know how to write and
read a stream.  Pages marked coming soon are planned and not written yet.

### Bringing an existing app
<a href="#bringing-an-existing-app"></a>

- [Kafka on X2](/txt/x2sdk/README.md#kafka-on-x2) and
  [NATS on X2](/txt/x2sdk/README.md#nats-on-x2): point a stock Kafka or NATS
  client at a gateway.
- [Moving a Kafka app to X2](/txt/x2sdk/guides/kafka.md): give the app its
  topics, check its config, and see what it gains on X2.

### Running a cluster
<a href="#running-a-cluster"></a>

- [Running X2 on your machine](/txt/x2sdk/guides/local.md): run the SDK image
  as a Kubernetes pod, or X2 on Linux from the release tarballs.
- [Describing a cluster](/txt/x2sdk/guides/cluster.md): write the cluster's
  file, check it, and make the instance directory its nodes start from.
- [Deploying a cluster on AWS](/txt/x2sdk/guides/deploy.md): make the machines
  with Terraform, run the nodes with Ansible, and run a benchmark beside them.
- [Serving the UI](/txt/x2sdk/guides/ui.md): serve the browser console for an
  instance, in the SDK image or on a Linux host.
- [Configuring x2ui](/txt/x2/x2ui.md): point the browser console at your
  cluster.

### Building on streams
<a href="#building-on-streams"></a>

- [An account service over request and reply](/txt/x2sdk/samples/samp_rpc.md):
  run request and reply over streams.
- [A claim check](/txt/x2sdk/samples/samp_vod.md#a-segment-record-is-a-claim-check):
  pass a payload too large for one record as a record that names it.
- [Reading a key-value stream](/txt/x2/kvstream.md): follow a keyed stream and
  read a key's newest value.
- [Indexes](/txt/x2/index.md): declare an index on a stream and read records by
  key or key range.
- [Adding a schema to a stream](/txt/x2sdk/guides/schema.md): register an Avro
  schema, publish records encoded by it, and read their fields by name.
- [Running a cluster command from your program](/txt/x2sdk/guides/command.md):
  create a stream or change its ACL from your own code.

### Writing native programs
<a href="#writing-native-programs"></a>

- [Making your own program from a sample](/txt/x2sdk/getting-started.md#making-your-own-program-from-a-sample):
  copy a sample into a target of your own.
- [RocksDB state](/txt/x2/rocksdb-state.md): opt a reader in to keeping its
  keyed state in a local RocksDB, which its checkpoints carry.
- [The openacr tutorials](/txt/tut/tut01.md), tut01 to tut09: build and change the C++ with
  the toolchain the samples use.
