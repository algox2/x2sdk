## Describing a cluster
<a href="#describing-a-cluster"></a>

An X2 cluster is configured by one YAML file, its cluster file.  It names the
cluster's networks, its machines, the nodes that run on them and the size of
the hosts.  `x2topo` reads the file, checks every value, and writes the rows
that `x2fs` turns into the cluster's first state, its instance directory.
Every node starts from that directory, so the file is all the configuration a
cluster has.

The steps below run in the x2sdk container, or in any SDK clone with the
binaries built, since `x2topo` and `x2fs` are binaries the SDK carries.

### Start from a sample or the template
<a href="#start-from-a-sample-or-the-template"></a>

A cluster's file lives at `x2sdk/conf/cluster/<name>.yaml`.  The SDK ships six
samples.  A name that ends in p sets `perf: Y`, which dedicates cores and memory
to each node; the hosts are sized for that ([The sample
clusters](/txt/x2sdk/guides/deploy.md#the-sample-clusters)).

| sample         | hosts |
| -------------- | ----- |
| `aws-amd64-4`  | four EC2 c7a.xlarge hosts, perf off, the shape CI runs its benchtests on |
| `aws-amd64-1p` | one EC2 r8a.4xlarge host |
| `aws-amd64-4p` | four EC2 r8a.4xlarge hosts, three interfaces and two EBS volumes each |
| `aws-arm64-1p` | one EC2 r8g.4xlarge host (Graviton) |
| `aws-arm64-4p` | the same on r8g.4xlarge (Graviton) |
| `lat-amd64-4p` | four Latitude f4.metal.small hosts, an `int` network of another kind, public addresses from the lease |

Copy the sample closest to your hosts under your cluster's name, or print a
file with every key, an example value and a comment.  The cluster's name is
also the first part of each data volume's name, so the copy renames both:

```bash
sed 's/aws-amd64-4p/mycluster/g' x2sdk/conf/cluster/aws-amd64-4p.yaml > x2sdk/conf/cluster/mycluster.yaml
x2topo mycluster -printtmpl > x2sdk/conf/cluster/mycluster.yaml   # or start from the template
```

### Name the networks, the hosts and the nodes
<a href="#name-the-networks-the-hosts-and-the-nodes"></a>

A cluster has three networks.  Operators reach a node on `ctrl`; the nodes
reach one another on `int`; clients reach the gateways on `ext`.  Give each
one its address range.  Then list the hosts, each with its address on each network and its
data drives, and place the nodes on the hosts by name:

```yaml
name: mycluster
hostsize: r8a.4xlarge
devtype: ec2
networks:
  ctrl: {cidr: 10.20.1.0/24}
  int: {cidr: 10.20.3.0/24}
  ext: {cidr: 10.20.2.0/24}
disks:
  commit: [mycluster.x2.data1]
hosts:
  - name: h1
    ctrl: 10.20.1.11
    int: 10.20.3.11
    ext: 10.20.2.11
    drives:
      - {device: sdf, size: 100G, mount: /mnt/data-1, label: x2.data1}
nodes: [h1]
```

A node stores its data on every volume under `disks.commit` that its host
mounts, under that label.  A drive's `size` bounds the retention x2topo accepts
([The drives](/txt/x2sdk/guides/sizing.md#the-drives)).  List the host that
serves x2ui under `hosts` too, with an address on ctrl and ext, and place it under `ui: [ui1]`; x2ui needs nothing
else, since it reads the cluster's gateways from the cluster and holds no token: a
browser signs in by the link x2ui prints, and one with no token is anon.  Set
`kind` on `int` to match the hosts' network.  `x2topo -printtmpl` lists the
values.  When a network runs on a particular port, name it:
`nic: nic1` for the port itself, or `pf: nic2` for a virtual function of that
port.

### Pick the host size
<a href="#pick-the-host-size"></a>

`hostsize` names your hosts by the provider's own name: an EC2 instance type,
such as `r8a.4xlarge`, or a Latitude plan, such as `f4.metal.small`.
[Sizing a cluster](/txt/x2sdk/guides/sizing.md) gives how to pick the type, the
node count and the drives.  The deploy
makes the hosts at that size.  `devtype` says what the hosts are for: `ec2` for
an EC2 instance, `lbm` for a Latitude machine rented for the cluster, `server`
for a machine that stays up.  x2topo records the two together as each host's
hardware model, as `r8a.4xlarge/ec2`.  A host may state a `hostsize` or a
`devtype` of its own in place of the file's.  The AWS samples give the x2ui
host a small size, as in
`{name: ui1, hostsize: c8a.large, ctrl: 10.20.1.30, ext: 10.20.2.30}`.
On AWS, OpenTofu makes each root volume 20 GB; a host of a cluster or a bench
file with `root_gb: <n>` gets n GB.
Every host of an AWS cluster has the architecture of the file's `hostsize`,
since it picks the machine image.  Size the cluster to
its hosts with the topology attributes, which set how many processes a node runs
and how much memory it takes.  `x2topo -printtmpl` lists every attribute with
what it does.  [Tuning a cluster](/txt/x2sdk/guides/tuning.md) gives the
attributes that move latency, throughput, durability and recovery, and
[Measuring a cluster's performance](/txt/x2sdk/guides/performance.md) how to
measure the effect of each.

### Size the record allowance
<a href="#size-the-record-allowance"></a>

`maxpayload` is the largest record a client may submit, headers included, 65536
by default.  A Kafka batch with one record over it is refused whole with
MESSAGE_TOO_LARGE, and an OpenTelemetry Collector's Kafka exporter drops the
records it was refused.  At the Collector's default batch a record carries about
70 KB, so a cluster that takes OpenTelemetry data sets `maxpayload: 1048576`, as
the samples whose name ends in p do.  `aws-amd64-4`, the shape CI runs its
benchtests on, keeps 65536.  Each lane that carries a record and each cache chunk
grows with the allowance, so a node needs more shared memory: `x2topo` prints it
as each node's `shmmb`.

To raise it on a running cluster, update the topology as root, then stop every
node and start them again:

```bash
echo 'topo -update -maxpayload:1048576' | x2cli -r
x2ctl <cluster> -stop
x2ctl <cluster> -start
```

Every process sizes its lanes from the snapshot its node's store holds.  So
`topo -update` refuses while a node is down, and answers once every node's store
holds a snapshot of the cluster's state with the new value.  A node started while
the others still run is refused and recorded offline with the reason
`maxpayload ... differs from the running cluster's ...; restart every node`, so
the cluster never runs two allowances.

At its deadline the answer names the nodes whose store holds no such snapshot
yet.  A node among them that stops before its store catches up is the one node
that starts with the previous value; the cluster records it offline with a
reason that says to save `/sys/cmd` to its `x2fs/sys/cmd.join`, as
`x2topo -addnode` prints, and to start it again.

### Pick the container runtime
<a href="#pick-the-container-runtime"></a>

`runtime` names how the deploy runs each node and console: `kubelet` (a static
pod, the default), `docker` or `podman`.  x2topo skips the key.  A host may
state a `runtime` of its own, as in `{name: ui1, runtime: podman, ...}`.
[Pick the container runtime](/txt/x2sdk/guides/deploy.md#pick-the-container-runtime)
says what each runtime installs on the hosts.

Coming soon: deploying X2 to a Kubernetes cluster with a Helm chart.

### Serve TLS and name the users
<a href="#serve-tls-and-name-the-users"></a>

`tls` makes the gateways serve their TLS ports, such as `kafkas`, with a
certificate per node that the deploy issues under a CA of the cluster's own.
`users` names the principals a client logs in as over SASL SCRAM-SHA-256 or
SCRAM-SHA-512, each with a token the deploy mints.  x2topo skips both keys.

```yaml
tls: {anon: N, san: ["DNS:kafka.example.com"]}
users:
  - {name: collector}
  - {name: clickhouse}
```

- `tls.anon`: `Y` admits a Kafka client that has not logged in on a TLS port;
  the default `N` closes its connection at its first request past the SASL
  exchange.  The other protocols' TLS ports admit anon either way.
- `tls.san`: names the certificates carry besides each node's host name and
  addresses, in OpenSSL's form, as a load balancer's name.
- `users[].name`: the principal to make; its token lands on the machine that
  runs the deploy, never on a host.

[Serve TLS and make the users](/txt/x2sdk/guides/deploy.md#serve-tls-and-make-the-users)
says where the CA and the keys live and how a client trusts them.
[Securing a cluster](/txt/x2sdk/guides/security.md) says what the users may
read and write, and how to grant it.

### Leave the provider's addresses to the lease file
<a href="#leave-the-provider-s-addresses-to-the-lease-file"></a>

Some providers give a host its public address only when they rent it.  Write
`lease` for each such address, and for the range of its network:

```yaml
networks:
  ext: {cidr: lease, nic: nic1}
hosts:
  - {name: h1, ext: lease, ...}
```

Once the hosts are rented, write their addresses to `mycluster.lease.yaml`
beside the cluster file.

```yaml
hosts:
  - {name: h1, ext: 185.10.0.10}
```

### Check the file and make the instance
<a href="#check-the-file-and-make-the-instance"></a>

Check the file.  `x2topo` refuses a bad value with the path that carried it,
such as `hosts.0.drives.0.mount`:

```bash
x2topo -cfg:mycluster -check > /dev/null
```

Then make the instance directory every node starts from.  `x2fs` allocates
the topology from the cluster file, so the tree's data stays as it was:

```bash
x2fs -create -topo:mycluster -path:run/x2.mycluster
```

The instance directory holds the cluster's first state, the gateway addresses
in `data/atfdb/var.ssim`, the first credentials in `data/atfdb/token.ssim`, the
cluster's identity (`x2fs/X2GUID` and `fabric.cookie`), and a copy of the
cluster file.  Copy this one directory to every node, as files, a volume or a
Kubernetes Secret, and start each node from its copy with
`x2sup -initdir:<dir> -proc:mycluster.x2sup-<n>-0`, where node n runs on the
n-th host under `nodes`.

Coming soon: backing up and restoring a cluster's streams and state, and
recovering a cluster on new machines.

Coming soon: deploying a cluster on your own hosts or another cloud.

WARNING: run `x2fs -create` once per cluster.  Each run mints a new identity,
and a node drops every datagram from a node of another identity, so nodes
made by separate runs never form: each one's `x2txn` waits for a peer and logs
`x2txn.foreigncookie` with the remedy once a minute.

To see every row the file makes, print them:

```bash
x2topo -cfg:mycluster -printssim
```
