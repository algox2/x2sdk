<!-- This file is a copy of txt/x2sdk/README.md -->
<!-- Don't edit this file, edit txt/x2sdk/README.md -->
## X2 SDK
<a href="#x2-sdk"></a>

![AlgoX2](/txt/x2sdk/img/algox2-logo.svg)

> [!NOTE]
> This is the alpha of the X2 SDK.  We are still working on:
>
> - publishing the clients to package managers.  Until then, vendor a client's code from this repository into your app;
> - stable, high-level APIs in each SDK language;
> - improvements to the clients in languages other than C++: gateway discovery, TLS and more;
> - signed release tarballs and images, which a script checks before it unpacks them;
> - registering your own message types on `/sys/schema`, the way an Avro schema is registered today.

_The Data Streaming Operating System, built by the architects of the NYSE exchange_

Agents: see [AGENTS.md](/AGENTS.md) in this repo to get started.

X2 is a modern, high-performance streaming platform built by the team who architected the NYSE exchange, which powers tens of billions of orders daily. While the team's heritage is in mission-critical financial systems, X2 is designed for streaming use cases big and small: millions of topics and streams, tens of millions of messages per second, exactly-once semantics by default, and powerful in-cluster processing that makes streaming systems simpler to build.

This repo is the open-source SDK for building on top of X2. It contains tools to get started with running X2, client libraries, and sample apps that will help you get a feel for X2 and build something incredible.

### Access
<a href="#access"></a>

The repository github.com/algox2/x2sdk is private, and so are its images on
`ghcr.io/algox2`, `x2sdk`, `x2-server` and `x2-ui`, which take the
repository's access: a GitHub user with read access to the repository can
clone it, download its release tarballs and pull its images.  To get that
access, write to [sales@algox2.com](mailto:sales@algox2.com) with your GitHub
user name.

The clone and the release downloads go through the GitHub CLI, `gh`, signed
in to your account:

```bash
gh auth login
```

The images take a separate login.  ghcr.io takes a personal access token
(classic) alone, so create one at https://github.com/settings/tokens/new with
the `read:packages` scope and no other.  When your organization requires SSO,
authorize the token for it.  Log docker in, and paste the token at the
password prompt, which keeps it off the command line:

```bash
docker login ghcr.io -u <your GitHub user>
```

podman takes the same line as `podman login`.  `x2sdk-deploy` and the deploy
guide run the image as root, so log root's docker in too:

```bash
sudo docker login ghcr.io -u <your GitHub user>
```

A browser session on github.com is no login for docker: without one, ghcr.io
refuses every pull of the images.

### Quick Start
<a href="#quick-start"></a>
X2 takes a different approach to streaming. We call it an operating system because you can interact with it like one. You can poke around and get a feel for X2 locally, once you have [access](#access):

```bash
gh repo clone algox2/x2sdk -- --depth 1
cd x2sdk
x2sdk/bin/x2sdk-start
```

`x2sdk-start` starts the SDK image in docker, or in podman when there is no
docker, prints the `docker run` line it runs, and opens a shell in the SDK with
the tools on `PATH`.  Under docker it gives the container the seccomp profile
beside it in the clone, `x2sdk/conf/x2-seccomp.json`.
[Running X2 on your machine](/txt/x2sdk/guides/local.md) runs X2 as a
Kubernetes pod or on Linux without a container.

Run `x2tour` first.  It starts a one-node X2 and walks you through tutorials 1
and 2 in the shell: each step explains an idea, runs a command and explains what
it printed.  Press `s` at any step to try commands yourself, and `q` to quit.

```bash
x2tour
```

To start X2 by hand, with its UI, and open its console:

```bash
x2sup -temp -daemon -ui   # returns once the instance is ready
x2cli
```

`x2sup` prints the UI's sign-in link, `http://localhost:3000/#token=<token>`.
Open it in a browser on your host, and the UI signs in to the instance.

In X2, everything is a stream, the same way everything in Unix is a file. You can use `x2cli` to see the full tree of streams that make up a cluster:

```
ls /
```

- `/sys` holds the streams that control the cluster: `/sys/cmd` is the cluster-wide command stream, and `/sys/txn` holds the partitions, each of which gives the streams placed in it one shared order.
- `/public` holds streams anyone can read and write.
- `/home` holds a home directory per user.
- `/topic` is where Kafka clients find their topics: each one is a link to the streams behind it.
- `/cut` holds consumer positions.
- `/group` holds Kafka consumer groups, and `/nats` the JetStream streams.

The rest, such as `/dev` and `/tty`, are for X2's own tools.

Try making a few streams:

```
path /public/hello -create
path /public/orders -create -npart:3
ls /public
stream
```

`/public/orders` is a directory with three streams in it, `part-0` to `part-2`. That is all a partitioned topic is in X2, and we will point Kafka at it below.

You don't have to leave `x2cli` to look inside a stream. Every command the cluster has run is a record on `/sys/cmd`, including the ones you just typed. `x2cli` signs in as `anon`, which cannot read `/sys/cmd`, so start it as root with `x2cli -r` for this:

```
read /sys/cmd@-5..
```

#### Reading and Writing to Streams
<a href="#reading-and-writing-to-streams"></a>

If you think of `x2cli` as your control plane for X2 (don't worry, you can also interact programmatically), then think of `x2read` and `x2write` as your data plane. `x2write` does not create a stream, so make one for Star Wars in `x2cli` first:

```
path /public/starwars -create
```

Exit out of `x2cli`. In one terminal, follow the stream:

```bash
x2read /public/starwars@0..
```

and in another (`docker exec -it <container> bash` opens one; `docker ps`
names the container), write to it:

```bash
cat </dev/tcp/towel.blinkenlights.nl/23 | x2write /public/starwars
```

#### Pushing some real traffic
<a href="#pushing-some-real-traffic"></a>

`x2bench` makes it easy to push some real traffic.  It signs in as the `bench` user, which a new instance keeps disabled, so enable it once as root, in `x2cli -r`:

```
user bench -update -enable:Y
```

Then try it out with 8 publishers and 8 subscribers over 16 streams:

```bash
x2bench -flow:'8,B=/public/bench:16,attach:sock' -flow:'B,8,attach:sock' -msg_size:1K -nmsg:1M
```

It prints a table of the rates and latencies it measured.  [Measuring a cluster's performance](/txt/x2sdk/guides/performance.md) lists the benchmarks the SDK carries and shows how to write your own, and [Tuning a cluster](/txt/x2sdk/guides/tuning.md) gives the settings that move the figures.  The run writes its messages to the streams `/public/bench-0` to `/public/bench-15`.  Once it ends, `stream` in `x2cli` shows how many messages and bytes each one holds:

```
stream /public/bench-%
```

#### We have a UI too, a pretty good one
<a href="#we-have-a-ui-too-a-pretty-good-one"></a>

`x2sup -temp -daemon -ui` in the quick start serves the UI at http://localhost:3000.  It shows the traffic through each node as it flows:

![The UI's dataflow view during an x2bench run](/txt/x2sdk/img/ui-dataflow.png)

the tree of streams, the same one `ls /` prints:

![The UI's stream tree](/txt/x2sdk/img/ui-streams.png)

the messages in a stream, with the type, timestamp and fields of each one:

![The UI's message reader on a stream of x2bench traffic](/txt/x2sdk/img/ui-messages.png)

and dashboards with charts of what each process and gateway does over time:

![The UI's monitoring dashboard with process and gateway charts](/txt/x2sdk/img/ui-monitoring.png)

[Monitoring a cluster](/txt/x2sdk/guides/monitoring.md) lists every metric these charts draw, how `x2cli` and a Prometheus scraper read them, and where the alarms are.

For an instance that you started without `-ui`, run `x2ui`: it finds the instance the way `x2cli` does, and serves the same page until you stop it.  [Serving and using the UI](/txt/x2sdk/guides/ui.md) covers the other ways to run it, each of its pages, and connecting an AI client.

### Verifying a release
<a href="#verifying-a-release"></a>

AlgoX2 signs each image on ghcr.io and the `SHA256SUMS` of each release with one
key.  Its public half is `x2sdk/conf/x2release.pub` in this repository, and each
release's notes print it too.  Check what you downloaded with
[cosign](https://github.com/sigstore/cosign) 2.6 and that key:

```bash
cosign verify --key x2release.pub ghcr.io/algox2/x2-ui:<version>
cosign verify-blob --key x2release.pub --signature SHA256SUMS.sig SHA256SUMS
sha256sum -c SHA256SUMS
```

The first line checks an image; name each image you pull.  The second checks
the sums against their signature, a file of the release, and the third checks
the tarballs against the sums.

### Docs
<a href="#docs"></a>

| section                                          | what you'll find                                                                                               | key docs |
| ------------------------------------------------ | -------------------------------------------------------------------------------------------------------------- | -------- |
| [Getting started](/txt/x2sdk/getting-started.md) | Tutorials that take you from a local X2 to a program of your own, then complete sample apps to copy from.      | [A local X2](/txt/x2sdk/tutorials/tut01.md), [Writing and reading a stream](/txt/x2sdk/tutorials/tut02.md), [A client in C++](/txt/x2sdk/tutorials/tut03.md), [the samples](/txt/x2sdk/getting-started.md#samples) |
| [Guides](/txt/x2sdk/guides.md)                   | How to get one job done: bring a Kafka or NATS app; try, evaluate, deploy and run a cluster; build on streams. | [Kafka on X2](#kafka-on-x2), [NATS on X2](#nats-on-x2), [Request and reply](/txt/x2sdk/samples/samp_rpc.md), [Indexes](/txt/x2/index.md) |
| [Reference](/txt/x2sdk/reference.md)             | Facts to look up: every tool's options, every cluster command, every protocol message.                         | [x2cli](/txt/exe/x2cli/README.md), [x2read](/txt/exe/x2read/README.md), [x2write](/txt/exe/x2write/README.md), [The client protocol](/txt/protocol/x2/README.md) |
| [How X2 works](/txt/x2sdk/how-x2-works.md)       | What X2 guarantees: how records get their order, how readers save their place, what happens when a node fails. | [How X2 thinks](/txt/x2/how-x2-thinks.md), [Architecture](/txt/x2/architecture.md), [Data safety](/txt/x2/data-safety.md), [Cut and checkpoint](/txt/x2/checkpoint.md), [Idempotency](/txt/x2/idempotency.md) |

### Deploying your first cluster
<a href="#deploying-your-first-cluster"></a>
Local is fun and all, but you probably want a cluster for the real fun. The SDK
carries sample clusters in `x2sdk/conf/cluster`, and an OpenTofu module and
Ansible playbooks in `x2sdk/conf` that deploy one on AWS. To bring up
`aws-amd64-4p`, four EC2 hosts, with AWS credentials in your shell:

```bash
tofu -chdir=x2sdk/conf/tofu init
tofu -chdir=x2sdk/conf/tofu apply -var cluster=aws-amd64-4p -var admin_cidr=<your range>
mkdir -p temp/deploy
tofu -chdir=x2sdk/conf/tofu output -json > temp/deploy/aws-amd64-4p.tf.json
(cd x2sdk/conf/deploy && ansible-playbook deploy.yml -e cluster=aws-amd64-4p -e x2_image=<registry>/x2-server:<tag>)
```

OpenTofu makes the machines, and gives each one a public address. Ansible
makes the instance directory `temp/deploy/aws-amd64-4p`, and runs each node in
an x2-server container, as a static pod of the kubelet unless the cluster file
names docker or podman (coming soon: deploying X2 to a Kubernetes cluster with a Helm chart). Connect with `x2cli` at a node's public address, on
the port of its x2-ctrl gateway, 21061 (`grep x2-ctrl temp/deploy/aws-amd64-4p/topo.ssim`). [Deploying a cluster on AWS](/txt/x2sdk/guides/deploy.md)
explains each step, lists the other sample clusters, and shows how to remove
the machines when you are done.  [Sizing a cluster](/txt/x2sdk/guides/sizing.md)
picks the node count, the instance type and the drives for your own workload.
[Reach the metrics and alarms](/txt/x2sdk/guides/deploy.md#reach-the-metrics-and-alarms) says where the deployed cluster serves them.

(No AWS? We are working on a cloud service, and then you won't need any of this. For now, point your friendly agent at the OpenTofu and tell it what you want instead. It's a pretty simple setup.)

This environment is real enough to give you a sense of how X2's clustered capabilities could look in production, but its operations and security are not. The cluster has no automatic recovery, and every machine is open to the range you give as `admin_cidr`. [Securing a cluster](/txt/x2sdk/guides/security.md) says what a client in that range may do, and how to fence directories and streams per user. So even though we hope you will want to start shipping real apps on X2 right away, please don't use this cluster in production.

### Building your first app
<a href="#building-your-first-app"></a>
X2 has a lot of different entry points, and we want to meet you where you are. If you already have an app that speaks Kafka or NATS, you can just point your existing code at X2.

#### Kafka on X2
<a href="#kafka-on-x2"></a>

An X2 gateway is a Kafka broker as far as a Kafka client is concerned. Point `bootstrap.servers` at a gateway's Kafka address, which `x2cfg -gw:kafka-0` prints, and leave the rest of your producer and consumer config alone: keys, serializers, consumer groups and `auto.offset.reset` all work as they do against Kafka.

Kafka finds topics under `/topic`. To make the three-partition `/public/orders` from earlier a Kafka topic, link it in `x2cli`:

```
path /topic/orders -create -linkto:/public/orders
```

Then produce and consume with any Kafka client, for example kcat:

```bash
KAFKA=$(x2cfg -gw:kafka-0)
echo "order-42" | kcat -b $KAFKA -t orders -P
kcat -b $KAFKA -t orders -C
```

A `-temp` instance picks its own ports, so the address is not the usual 9092.

A topic a client asks to auto-create gets one partition. The full list of supported Kafka APIs is in [txt/x2/protocols.md](/txt/x2/protocols.md#kafka), and [Moving a Kafka app to X2](/txt/x2sdk/guides/kafka.md) walks through a producer and a consumer group.

#### NATS on X2
<a href="#nats-on-x2"></a>

X2 gateways speak Core NATS, and JetStream streams and consumers, on the address `x2cfg -gw:nats-0` prints (a `-temp` instance does not use 4222). A subject is a stream name with the dots turned into slashes, so `public.hello` is `/public/hello`, the stream you made earlier. X2 doesn't create a stream just because you published to it, so make the stream first.

```bash
nats -s nats://$(x2cfg -gw:nats-0) sub public.hello
nats -s nats://$(x2cfg -gw:nats-0) pub public.hello "hello from NATS"
```

Wildcards, request/reply and queue groups work across gateways. The details are in [txt/x2/protocols.md](/txt/x2/protocols.md#nats).

#### Apps on X2
<a href="#apps-on-x2"></a>

To get all the benefits of X2, you will need to use the X2 API. First, we need to explain a bit about how we approach the protocol and designing SDKs.

##### A note on how X2 clients are built

(TL;DR: if you are familiar with how the Rust community thinks about "sans-IO" crates, that is the model we follow for all languages, which makes it easier to integrate and build your own abstractions.)

Our goal with X2 SDKs is _not_ to have one rigid programming interface that gets bent to work in a lot of different ways, such as the canonical Kafka producer/consumer APIs. Instead, we think of X2 more like a database protocol, where there will be lots of different levels of abstraction you might put around X2 depending on your needs and use cases.

Need to one-shot write some data to a stream in between some business logic, like you would with a random DB write? You can do that.
Want to integrate X2 into an existing actor or RPC model that entirely abstracts over X2, like an ORM abstracts over a DB? That should be doable too.

To make that possible, a ton of thought has gone into the X2 protocol and the SDKs. Here are a few key principles:

* **Keep the protocol as simple as it needs to be** - X2 is *significantly* simpler than other streaming protocols, but it still has _some_ smarts in the client. Session establishment, optimal gateway placement and automatic reconnection need to be there. But there is no consumer group coordination, no client-side batching, or other really complex state.
* **A strong focus on correctness and performance** - Since we still have some client smarts, we care **a lot** about giving clients a foundation that ensures correctness while being high-performance and easy to integrate.
* **Include simple abstractions, make it easy to create your own** - To make X2 approachable, we need to include some high-level abstractions, but they are _not_ intended to be the only way to use X2.

To deliver on all those principles, every SDK has the same two parts.

1. **The x2cli library** - Each language's client SDK is built around an x2cli library, the protocol logic, which has no IO or threads of its own. It models the client from start to end: connecting, authenticating, sending and receiving, reconnecting, etc. It does not model concepts like a producer or consumer. Your code calls it to open, publish, read and sync, and it answers with events. By modeling the protocol the same way in each language, we get consistency.
2. **The event loop** - A standard event loop runs the x2cli library and your code on one thread. It waits for the next input, such as bytes from the gateway, a timer or a line your program reads, and handles it completely before taking the next one. Your code is a handler that receives each event in turn and makes its requests from there, so it always sees an event before its next request. This is how the C++ library runs every C++ tool.

##### High-level APIs

This approach gives us low-level, message-oriented SDKs that ensure correctness, but they aren't very idiomatic, or as high level as your typical producer/consumer pattern. They are the foundation for the third principle above, and the high-level part is still to come. Our goal is to use your feedback to build strong high-level abstractions that make it easy not just to send and receive messages, but to work with schemas, management actions and the rest, in SDKs that are natural to use in each language. Until then, [Running a cluster command from your program](/txt/x2sdk/guides/command.md) shows how to create a stream or change an ACL from the low-level API.

##### Supported SDKs and versioning

The [language table](#languages) shows which of these parts each language has today.

Each SDK speaks one protocol version, major.minor, which every client sends to
the gateway when it connects.  A gateway serves a client with its own major and
a minor at most its own.  So a client keeps working with gateways from later
releases until the major changes.  `acr dmmeta.nsversion:x2` prints the version
that a release speaks.

A change that adds to the protocol raises the minor.  A change to an existing
message raises the major, which every older client then has to follow.  A
gateway refuses a client outside what it serves with `Bad_signature` and the
text `Client protocol version <client> unsupported; this gateway accepts
<major>.0..<major>.<minor>`.  Upgrade the SDK to a version in that range.

The release number, `sdk-<version>`, promises nothing about the protocol.  Two
releases may speak the same protocol version, and a client of one works with the
gateway of the other.

### What's here
<a href="#what-s-here"></a>
#### Userland tools
<a href="#userland-tools"></a>

These run outside the cluster and talk to it like any other client.

| tool                                  | what it does |
| ------------------------------------- | ------------ |
| [x2cli](/txt/exe/x2cli/README.md)     | the console: runs cluster commands like `path`, `userproc` and `acl` |
| [x2read](/txt/exe/x2read/README.md)   | reads streams by position, key or key range, and follows their end |
| [x2write](/txt/exe/x2write/README.md) | publishes from stdin: text, typed messages, key-value pairs or Avro |
| [x2sync](/txt/exe/x2sync/README.md)   | syncs append-only files between a directory and streams |
| [x2cdc](/txt/exe/x2cdc/README.md)     | copies a Postgres database's committed changes into a stream |
| [x2s3](/txt/exe/x2s3/README.md)       | exports streams to S3 |
| [x2bench](/txt/exe/x2bench/README.md) | measures a cluster's publish and read rates and latencies |
| x2ui                                  | the web console, source under `ts/x2ui` |

You don't need any of these to use X2 from an existing app: stock `kcat`, `nats`, `mosquitto_pub`, `redis-cli` and `psql` all work against X2's gateways too (see [Kafka on X2](#kafka-on-x2) and [NATS on X2](#nats-on-x2)).

#### Samples
<a href="#samples"></a>

Each sample is a small, complete app with a walk-through.  [Getting started](/txt/x2sdk/getting-started.md#samples) lists them and the X2 features each one uses.  It also shows how to turn a sample into a program of your own.

#### Languages
<a href="#languages"></a>

Every language gets the same message types, generated from one schema, so every language reads and writes the same records. The client libraries differ in how much more they do. Today C++ is the full-featured client, and every tool and sample uses it. The others can read, follow and publish, and are catching up (see [Apps on X2](#apps-on-x2) for where we are taking them).  Python has two clients, by role.  `pyx2` is the C++ library loaded into Python ([pyx2](/txt/so/pyx2/README.md)), so it carries most of what the C++ client does: it runs as a userproc over shm, and the release ships it prebuilt.  `py/x2` is the pure-Python client over TCP, on its own event loop or on asyncio, built on the same x2cli contract as the Go, Rust, TypeScript and Java clients, and one wheel of it installs anywhere.

|                                           | C++                   | TypeScript            | Go                             | Python                       | pyx2                             | Rust                                     | Java |
| ----------------------------------------- | --------------------- | --------------------- | ------------------------------ | ---------------------------- | -------------------------------- | ---------------------------------------- | ---- |
| library                                   | `cpp/lib_x2cli`       | `ts/lib_x2cli`        | `go/x2`                        | `py/x2`                      | `pyx2`                           | `rs/x2`                                  | `java/x2` |
| try it with                               | every tool and sample | `ts/x2cli`, `ts/x2ui` | `go/cmd/gox2read`, `gox2write` | `py/x2read.py`, `x2write.py` | `py/pyx2read.py`, `pyx2write.py` | `rs/x2/src/bin/rsx2read`, `rsx2write.rs` | `java/bin/x2read`, `x2write` |
| x2cli library                             | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| event loop                                | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| message structs generated from the schema | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| connect and authenticate with a token     | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| authenticate as a named user or as root   | ✓                     |                       |                                |                              | ✓                                |                                          |  |
| TLS                                       | ✓                     | wss                   |                                |                              | ✓                                |                                          |  |
| a gateway list, failing over to the next  | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| gateway policy: first, random, lb, home   | ✓                     |                       |                                |                              | ✓                                |                                          |  |
| reconnect, reopening streams and reads    | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| read a range, and follow the stream's end | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| lane publish                              | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| append publish: exactly-once resubmission | ✓                     |                       |                                |                              | ✓                                |                                          |  |
| key and key-range reads on an index       | ✓                     | range                 |                                | ✓                            | ✓                                |                                          |  |
| checkpoint: cut, snapshot and resume      | ✓                     |                       |                                | ✓                            | ✓                                | ✓                                        |  |
| keyed state in RocksDB, in the checkpoint | ✓                     |                       |                                |                              |                                  |                                          |  |
| shadow run against the stored output      | ✓                     |                       |                                |                              |                                  |                                          |  |
| run as a native-api userproc over shm     | ✓                     |                       | ✓                              |                              | ✓                                | ✓                                        |  |
| publish metrics                           | ✓                     |                       |                                |                              |                                  |                                          |  |
| payload schemas and Avro                  | ✓                     |                       |                                |                              | ✓                                |                                          |  |
| send cluster commands                     | ✓                     | ✓                     |                                |                              |                                  |                                          |  |

Some cells need a word.  C++ key reads are written in `x2read` and `x2cli` over
the generated query messages, and TypeScript has the range query, which x2ui
uses.  Python reads a key address with `x2.KeyRead` in `py/x2` and with
`Connector.read` in pyx2.  TypeScript connects over a WebSocket, or over TCP to a `tcp://` address,
and dials a `wss://` address over TLS.  Run `pnpm test` in `ts/x2cli` to test the TypeScript library and its
clients; it needs Node and nothing else.  Go and Rust attach over shm as a userproc but read through
the gateway even there.  Python attaches over shm through pyx2: one `pyx2.so` loads into any CPython
3.10 or later, and the release carries it beside the server binaries.  pyx2 runs the C++ client there
because the shared-memory attach needs memory fences, which pure Python lacks, so `py/x2` connects over TCP alone.
Python's event loop runs on the calling thread (`x2.run`) or on asyncio
(`x2.aio.run`), and Rust's runs blocking (`x2::run`) or on tokio
(`x2::tokio::run`, behind the crate's `tokio` feature).  After a reconnect the
app hears the reopen's `UAOpenedMsg`, which carries the eof the stream opened
again at.  A lane eof counts every writer, so a writer cannot confirm that the
stream holds all of its records.

### Licensing
<a href="#licensing"></a>

The SDK, everything in this repository, is released under the
[Apache License 2.0](/LICENSE), with the notices in [NOTICE](/NOTICE).  You can
build on it, change it and ship it in your own products, commercial or not.

The X2 server is licensed under the
[AlgoX2 Evaluation License 1.0](/LICENSE-server.md).  That covers the
server binaries in the `x2-server`, `x2-ui` and `x2sdk-full` release tarballs,
and in the `x2-server`, `x2-ui` and `x2sdk` images.  Anyone, including a
company, can run the server under it to evaluate and test X2, but not on live
data.  Any other use needs a commercial license from AlgoX2: write to
[sales@algox2.com](mailto:sales@algox2.com) or use https://algox2.com/contact.

We are still exploring how to license the server, and open-sourcing it, or a
more permissive license, is part of that.  We welcome your feedback on it, at
the same address.  [Licensing](/txt/x2sdk/licensing.md) says which license covers each tarball and
image.
