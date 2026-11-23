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
mounts, under that label.  List the host that serves x2ui under `hosts` too, with an
address on ctrl and ext, and place it under `ui: [ui1]`; x2ui needs nothing
else, since it reads the cluster's gateways from the cluster and holds no token: a
browser signs in by the link x2ui prints, and one with no token is anon.  Set
`kind` on `int` to match the hosts' network.  `x2topo -printtmpl` lists the
values.  When a network runs on a particular port, name it:
`nic: nic1` for the port itself, or `pf: nic2` for a virtual function of that
port.

### Pick the host size
<a href="#pick-the-host-size"></a>

`hostsize` names your hosts by the provider's own name: an EC2 instance type,
such as `r8a.4xlarge`, or a Latitude plan, such as `f4.metal.small`.  The deploy
makes the hosts at that size.  `devtype` says what the hosts are for: `ec2` for
an EC2 instance, `lbm` for a Latitude machine rented for the cluster, `server`
for a machine that stays up.  x2topo records the two together as each host's
hardware model, as `r8a.4xlarge/ec2`.  A host may state a `hostsize` or a
`devtype` of its own in place of the file's.  The AWS samples give the x2ui
host a small size, as in
`{name: ui1, hostsize: c8a.large, ctrl: 10.20.1.30, ext: 10.20.2.30}`.
Every host of an AWS cluster has the architecture of the file's `hostsize`,
since it picks the machine image.  Size the cluster to
its hosts with the topology attributes, which set how many processes a node runs
and how much memory it takes.  `x2topo -printtmpl` lists every attribute with
what it does.

### Pick the container runtime
<a href="#pick-the-container-runtime"></a>

`runtime` names how the deploy runs each node and console: `kubelet` (a static
pod, the default), `docker` or `podman`.  x2topo skips the key.  A host may
state a `runtime` of its own, as in `{name: ui1, runtime: podman, ...}`.
[Pick the container runtime](/txt/x2sdk/guides/deploy.md#pick-the-container-runtime)
says what each runtime installs on the hosts.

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
in `data/atfdb/var.ssim`, the first credentials in `data/atfdb/token.ssim`, and
a copy of the cluster file.  Start a node from it with
`x2sup -initdir:<dir> -proc:mycluster.x2sup-<n>-0`, where node n runs on the
n-th host under `nodes`.

To see every row the file makes, print them:

```bash
x2topo -cfg:mycluster -printssim
```
