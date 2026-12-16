## Guides
<a href="#guides"></a>

A guide gets one job done.  The guides under [Running a cluster](#running-a-cluster)
follow the order an operator works in: try X2 on one machine, evaluate it on a
sample cluster, plan your own cluster, then deploy and run it.  Each stage says
what it needs.  The guides in the other sections assume you have a local X2
running, as the first [tutorial](/txt/x2sdk/tutorials/tut01.md) starts one, and
know how to write and read a stream.  A job marked coming soon has no guide
yet.

### Bringing an existing app
<a href="#bringing-an-existing-app"></a>

- [Kafka on X2](/txt/x2sdk/README.md#kafka-on-x2) and
  [NATS on X2](/txt/x2sdk/README.md#nats-on-x2): point a stock Kafka or NATS
  client at a gateway.
- [Moving a Kafka app to X2](/txt/x2sdk/guides/kafka.md): give the app its
  topics, check its config, and see what it gains on X2.

### Running a cluster
<a href="#running-a-cluster"></a>

Work through the stages in order.  Each entry names the question its guide
answers.

#### Trying X2 on one machine
<a href="#trying-x2-on-one-machine"></a>

You need a machine with docker or podman.

- Does it run, and what does it look like?  The
  [Quick Start](/txt/x2sdk/README.md#quick-start) starts the SDK image, a
  one-node X2 and a tour of the first two tutorials.
- How do I run X2 without the Quick Start's script?
  [Running X2 on your machine](/txt/x2sdk/guides/local.md): run the SDK image
  as a Kubernetes pod, or X2 on Linux from the release tarballs.

#### Evaluating on a sample cluster
<a href="#evaluating-on-a-sample-cluster"></a>

You need AWS credentials and a Linux host with docker or podman.  The stage
uses the sample clusters as they are.

- How do I get a cluster to test on?
  [Deploying a cluster on AWS](/txt/x2sdk/guides/deploy.md): pick one of two
  paths, then make the machines of a sample cluster and run its nodes over ssh
  ([Deploying a cluster over ssh](/txt/x2sdk/guides/deploy-ssh.md)) or on
  Amazon EKS ([Deploying a cluster on Amazon EKS](/txt/x2sdk/guides/deploy-eks.md)),
  or run every step of either path with
  [one script](/txt/x2sdk/guides/deploy.md#all-the-steps-in-one-script), which
  removes the machines when it ends.
- How fast is X2 on my load?
  [Measuring a cluster's performance](/txt/x2sdk/guides/performance.md): the
  latency and throughput the sample clusters measured, the benchtests the SDK
  carries, and how to measure your own workload.
- Does my Kafka app work unchanged?
  [Moving a Kafka app to X2](/txt/x2sdk/guides/kafka.md): give the app its
  topics, check its config, and confirm its consumer groups.
- What happens to the writes when a node stops?
  [Operating a cluster without a window](/txt/x2sdk/guides/operate.md): move a
  partition, drain a volume and stop a node under load, with measured times.
- How do I see what the cluster does?
  [Monitoring a cluster](/txt/x2sdk/guides/monitoring.md): read every metric
  with x2cli or Prometheus, and find the alarms.

The evaluation is done when you can answer each of these.  Where the two
targets differ, each has its answer;
[Choosing a target](/txt/x2sdk/guides/deploy.md#choosing-a-target) sets them
side by side.

- Does it run?  [Quick Start](/txt/x2sdk/README.md#quick-start), then deploy a
  sample cluster.
  - ssh: [Deploy the cluster](/txt/x2sdk/guides/deploy-ssh.md#deploy-the-cluster);
    the deploy prints each node's x2cli line, and `x2diag gateway` in a node
    reads the cluster's health.
  - eks: [Deploy the cluster](/txt/x2sdk/guides/deploy-eks.md#deploy-the-cluster);
    the deploy waits for kubex2 to report every node up, and
    `kubectl -n x2 get x2cluster` shows the phase.
- Does my app work?  [Moving a Kafka app to X2](/txt/x2sdk/guides/kafka.md),
  [Kafka on X2](/txt/x2sdk/README.md#kafka-on-x2) and
  [NATS on X2](/txt/x2sdk/README.md#nats-on-x2), on both targets.  A client
  outside the VPC reaches the cluster as
  [Reach the cluster from outside its VPC](/txt/x2sdk/guides/deploy.md#reach-the-cluster-from-outside-its-vpc)
  says.
  - ssh: [Check the Kafka TLS port](/txt/x2sdk/guides/deploy-ssh.md#check-the-kafka-tls-port)
    logs in to a node's Kafka TLS port from a worker.
  - eks: the Kafka check does not run, and a `byoj` userproc does not run
    ([Limits](/txt/x2sdk/guides/deploy-eks.md#limits)).
- How fast is it on my load?
  [Measuring your own workload](/txt/x2sdk/guides/performance.md#measuring-your-own-workload),
  run with [Run a benchmark](/txt/x2sdk/guides/deploy.md#run-a-benchmark), the
  same line on both targets.
- What does it cost?  The cost per hour of each target, and the time of each
  step: [Choosing a target](/txt/x2sdk/guides/deploy.md#choosing-a-target).
- What survives a node stop?
  [Take a node out of service](/txt/x2sdk/guides/operate.md#take-a-node-out-of-service),
  on both targets.
  - ssh: the runtime starts a node again; a new image rolls one host at a time
    ([Deploy the cluster](/txt/x2sdk/guides/deploy-ssh.md#deploy-the-cluster));
    `tofu apply -replace` makes a lost instance again with its drives
    ([Make the machines](/txt/x2sdk/guides/deploy-ssh.md#make-the-machines)).
  - eks: the StatefulSet makes a node's pod again; kubex2 rolls one pod at a time
    and holds the roll on a silent gateway
    ([The roll and the gateway check](/txt/x2sdk/guides/deploy-eks.md#the-roll-and-the-gateway-check));
    a lost instance waits for `tofu apply -replace`, then `eks-instance.yml`
    ([Choosing a target](/txt/x2sdk/guides/deploy.md#choosing-a-target)).
- How do I move a running cluster to a new release?
  [Upgrade a cluster to a new release](/txt/x2sdk/guides/deploy.md#upgrade-a-cluster-to-a-new-release),
  on both targets: the new x2sdk container takes the old one's state, and the
  nodes roll onto the new image with their data.  A release of another message
  layout stops on its first node.
- How do I watch it?  [Alarms](/txt/x2sdk/guides/monitoring.md#alarms), the
  [metric table](/txt/x2sdk/guides/monitoring.md#metric-table) and
  [Reach the metrics and alarms](/txt/x2sdk/guides/deploy.md#reach-the-metrics-and-alarms),
  on both targets; on eks, the X2Cluster's status too
  ([The roll and the gateway check](/txt/x2sdk/guides/deploy-eks.md#the-roll-and-the-gateway-check)).
- What does the license allow?  [Licensing](/txt/x2sdk/licensing.md).

#### Planning your cluster
<a href="#planning-your-cluster"></a>

You need your workload's write rate, retention and number of copies.

- How many nodes, which instances, what drives?
  [Sizing a cluster](/txt/x2sdk/guides/sizing.md): turn a workload's write
  rate, retention and copies into a node count, an instance type and drives.
- How do I write that down?
  [Describing a cluster](/txt/x2sdk/guides/cluster.md): write the cluster's
  file, check it, and make the instance directory its nodes start from.
- Which settings trade latency, throughput, durability and cost?
  [Tuning a cluster](/txt/x2sdk/guides/tuning.md): the settings that move each
  figure, where each is set, and how to measure the change.
- Who may read and write what?
  [Securing a cluster](/txt/x2sdk/guides/security.md): see what a new cluster
  lets each principal do, then fence directories and streams per user and role.

#### Deploying and running
<a href="#deploying-and-running"></a>

You need your cluster file, AWS credentials and a Linux host with docker or
podman.

- How do I bring up my own cluster?
  [Deploying a cluster on AWS](/txt/x2sdk/guides/deploy.md): pick the ssh or
  the eks target, run the steps of its guide with your cluster file, and remove
  the machines when you are done.
- What do I scrape and alert on?
  [Monitoring a cluster](/txt/x2sdk/guides/monitoring.md): give a Prometheus
  scraper its token, and read each metric and alarm.
- How do I move load off a node or a drive?
  [Operating a cluster without a window](/txt/x2sdk/guides/operate.md): move a
  partition, drain a volume and take a node out of service while producers write.
- How do people browse the cluster, and how does an AI client reach it?
  [Serving and using the UI](/txt/x2sdk/guides/ui.md): serve the UI, sign in,
  find each page and the command behind it, and connect an AI client through
  `/mcp`.
- Which clusters does the UI offer?
  [Configuring x2ui](/txt/x2/x2ui.md): name the clusters, endpoints and web
  users the UI serves.
- How do I run X2 on Kubernetes?
  [Deploying a cluster on Amazon EKS](/txt/x2sdk/guides/deploy-eks.md): deploy the same
  cluster file to Amazon EKS, where the controller kubex2 runs each node as a
  pod on its host.

#### Coming soon
<a href="#coming-soon"></a>

These jobs have no guide yet.  Where a guide covers part of a job, the entry
links that part.

- Backing up, restoring and disaster recovery: copy a cluster's streams and
  state, bring them back on new machines, and recover a cluster that lost its
  hosts.  [The instance directory](/txt/x2sdk/guides/cluster.md#check-the-file-and-make-the-instance)
  holds a cluster's first state.
- Troubleshooting: read a node's logs, find why a request was refused, and
  collect what support needs.  [Alarms](/txt/x2sdk/guides/monitoring.md#alarms)
  says where a node reports a fault.
- Running on your own hosts or another cloud: deploy without the AWS module.
  [Check the file and make the instance](/txt/x2sdk/guides/cluster.md#check-the-file-and-make-the-instance)
  makes the directory every node starts from, on any host.
- Running across several zones: spread a cluster's hosts over availability
  zones.  [Make the ssh key and check the capacity](/txt/x2sdk/guides/deploy.md#make-the-ssh-key-and-check-the-capacity)
  puts every host in one zone.
- Cost per hour: the price of running each sample cluster for an hour.
  [The sample clusters](/txt/x2sdk/guides/deploy.md#the-sample-clusters) names
  each one's host type, nodes and workers.
- A monitoring kit: deploy a scraper, dashboards and alert rules with the
  cluster.  [Monitoring a cluster](/txt/x2sdk/guides/monitoring.md) gives the
  scrape configuration, every metric and the alarms.
- Kafka Connect: run Kafka Connect against a gateway.
  [Moving a Kafka app to X2](/txt/x2sdk/guides/kafka.md) covers producers,
  consumers and consumer groups.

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

- [Making your own program from a sample](/txt/x2sdk/advanced/openacr.md#making-your-own-program-from-a-sample):
  copy a sample into a target of your own.
- [RocksDB state](/txt/x2/rocksdb-state.md): opt a reader in to keeping its
  keyed state in a local RocksDB, which its checkpoints carry.
- [The openacr tutorials](/txt/tut/tut01.md), tut01 to tut09: build and change the C++ with
  the toolchain the samples use.
