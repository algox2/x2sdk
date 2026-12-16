## Deploying a cluster over ssh
<a href="#deploying-a-cluster-over-ssh"></a>

The ssh target, `X2SDK_TARGET=ssh` of `x2sdk-deploy` and its default, runs a
cluster file on plain EC2 machines.  OpenTofu's reference root,
`x2sdk/conf/tofu`, makes the machines at the file's addresses.  Ansible logs in
to each machine over ssh, prepares it, and runs each node as one x2-server
container under the runtime that the file names: the kubelet, docker, podman,
or native, a program run from the release's unpacked tarball.

Start with the steps of [Deploying a cluster on AWS](/txt/x2sdk/guides/deploy.md),
the start of both targets, through
[Make the ssh key and check the capacity](/txt/x2sdk/guides/deploy.md#make-the-ssh-key-and-check-the-capacity).
The steps below run in the x2sdk container, read its four variables, and run in
the zone that the capacity check wrote to `/tmp/az`.

### Make the machines
<a href="#make-the-machines"></a>

Run OpenTofu in the zone of `/tmp/az`.  `admin_cidr` is the range that reaches the
machines, here the address of this host:

```bash
tofu -chdir=x2sdk/conf/tofu init
tofu -chdir=x2sdk/conf/tofu apply -var cluster=$cluster -var bench=$bench -var az=$(cat /tmp/az) \
    -var admin_cidr=$(curl -sf https://checkip.amazonaws.com)/32
```

Write OpenTofu's output where the playbooks read it:

```bash
mkdir -p temp/deploy
tofu -chdir=x2sdk/conf/tofu output -json > temp/deploy/$cluster.tf.json
```

OpenTofu makes one subnet per network, one instance per host and worker, an
interface at each of the file's addresses, and a gp3 EBS volume per drive at its
full 1000 MB/s and 16000 IOPS.  Every address is private, and each machine's
ctrl interface also gets a public address, which AWS translates to the ctrl
address.  Replace a lost instance with
`tofu apply -replace='module.hosts.aws_instance.x2["h1"]'` and the other `-var`
flags; its drives stay, and it gets a new public address, which `tofu output`
gives.  Run `deploy.yml` after every `tofu apply`, since a new instance has a
new host key.  The replacement of one `aws-amd64-4` host takes about 5 minutes
of apply and 9 minutes until every node is up again.

The range that `admin_cidr` gives reaches every port of every machine's ctrl
and ext addresses, and so does the VPC; only the int addresses reach an int
address.  You reach the machines at the public address: ssh on port 22,
and x2cli on the port of the node's x2-ctrl gateway.  The AWS samples set
`portbase: 21000`, so the port is 21001 on `aws-amd64-4`.  The deploy prints
each node's x2cli line.  [Securing a cluster](/txt/x2sdk/guides/security.md)
says what a client inside that range may do on a new cluster, and how to fence
it.

### Deploy the cluster
<a href="#deploy-the-cluster"></a>

```bash
(cd x2sdk/conf/deploy && ansible-playbook deploy.yml -e cluster=$cluster -e x2_image=$server -e x2ui_image=$ui)
```

The playbook does the following:

1. Locally, run `x2fs -create`, which allocates the topology from the cluster
   file and makes the instance directory `temp/deploy/aws-amd64-4`.  The
   playbook prints the topology into it as `topo.ssim`, and leaves the tree's
   data as it was.  Then it waits for ssh on every machine the OpenTofu output
   lists, workers and extra hosts included, and writes each machine's ed25519
   host key, as `ssh-keyscan` reads it, into
   `temp/deploy/aws-amd64-4/known_hosts`.  Every ssh to the machines after
   that, Ansible's own, the bench's and the lines below, only reads that file
   and refuses a key it lacks or contradicts; nothing writes `~/.ssh/known_hosts`.
2. On each host, name each interface after its network, install the
   container runtime, and pull the image.  The int and ext interfaces each get
   a routing table that a rule picks by source address, so a reply leaves by
   the interface that holds its address: EC2 drops any other, and a client on
   another subnet of the VPC reaches every address of a node.  The first run boots the host again,
   so the names take effect.
3. Make an xfs filesystem on each drive, and mount it where the file says.
4. Copy the instance directory to `/srv/x2/aws-amd64-4` on each host, once,
   and on every run the rows that `x2tune` reads, `x2tune.ssim`, which the
   release that deploys writes from the topology.
5. Run each node: `x2sup -initdir:/instance` in a container named
   `x2-aws-amd64-4`.  The hosts whose node does not run, every host of a first
   deploy, start their nodes at once.  The hosts whose node runs roll, one host
   at a time.  On each host, a run that replaces the node stops the old node,
   runs `x2tune` from the image in a container that runs once, and then starts
   the new node.  `x2tune` sizes the huge-page pool to the pages the node maps,
   and lowers it only while no process on the host maps a huge page, so the
   pages of the old node come free before the new node starts.  A run that
   leaves the node alone stops nothing, and `x2tune` then only grows the pool.
   When `x2tune` refuses with `x2tune.mem_short`, the run stops on that host,
   with `x2tune`'s message, and the host's node stays stopped until a run starts it.
6. On each host under `ui`, copy the instance directory there too, and serve
   the console: `x2ui -initdir:/instance` from the `ui` image, in a container
   named `x2ui-aws-amd64-4`.

The playbook tells you how to reach the cluster, in this order:

- For each node, the lines that reach it: an ssh tunnel to the node's gateway, then x2cli
  through it:
  `Connect with: ssh -o UserKnownHostsFile=<instance>/known_hosts -o StrictHostKeyChecking=yes -f -N -L 127.0.0.1:<port>:<ctrl address>:<port> ubuntu@<address>; X2INITDIR=<instance> x2cli -gw:127.0.0.1:<port> -env:<cluster> -r`.
  x2cli sends a token in cleartext only to its own host, and the cluster serves no TLS,
  so ssh carries the connection, encrypted, to the node.  127.0.0.1 is not an address
  the instance lists, so `-env` names the cluster the instance's root token is for.
- For each UI host, once the page answers, the console's address and how to
  sign in: `Open the console at http://<address>:3000, and sign in on its
  connect dashboard with the ui token, which x2cfg -initdir:<instance> -token
  -user:ui prints`.  `tofu output console` prints the address again at
  any time.
- The command that prints the cluster's tokens:
  `Tokens: x2cfg -initdir:<instance> -token`.  The root token is the one
  `x2cli -r` signs in with, and the ui token the console's.

The console port admits what every port of the cluster admits: the VPC and
`admin_cidr`.  The console relays a browser with no token to the gateways as
anon, so a console open to more addresses than the gateways would open the
gateways to them.  The UI host holds no token: x2ui reads the gateways from
the instance, and each browser signs in with a token of its own.  The ui token reads every stream outside `/sys`, and
under `/sys` the cluster's tables on `/sys/cmd`, the alarms, the schemas and
the metrics; it reads no request, log, terminal or audit stream.  It writes
what role `all` writes, as a browser with no token does: `/public`, `/topic`,
`/nats`, `/cut`, `/dev`, and the pairing and console sessions under `/tty`.

On a network that reaches past the operator's clients, take write and create
from `all`, which the ui token and every client with no credential carry, and
grant them back to the roles of the people who write.  A role's grant outranks
the deny of `all` at the same level ([Evaluation](/txt/x2/acl.md#evaluation)).
As root:

```bash
x2cli -r <<'EOF'
acl /public -addperm:all:-wc
acl /topic -addperm:all:-wc
acl /nats -addperm:all:-wc
acl /cut -addperm:all:-wc
acl /dev -addperm:all:-w
acl /public -addperm:<role>:+wc
EOF
```

Repeat the last line for each tree and role that writes.

A cluster made by an older release keeps the rows that denied ui those
writes, since the cluster leaves a present row as it is.  On it, a console
signed in with the ui token is refused where the demos write: a VOD channel's
seeks and chat, the clicks of samp_agg and the calls of samp_rpc.  To let ui
write what `all` writes, delete them as root:

```bash
x2cli -r <<'EOF'
acl /public -delperm:ui
acl /topic -delperm:ui
acl /nats -delperm:ui
acl /cut -delperm:ui
acl /dev -delperm:ui
EOF
```

A cluster whose `/tty` row lacks the per-principal bit lets any user create
another user's pairing page.  Set it as root:

```bash
echo 'acl /tty -update -perprincipal:Y' | x2cli -r
```

Run the playbook again to bring a host back to this state.  A running node
whose image, pod or release is unchanged stays up.  A new `x2_image` rolls the
cluster: the playbook runs
one host's node, which restarts it on the new release, then runs `x2diag
gateway` in that node until it reads every node up and every gateway answering,
and only then goes to the next host.  The wait follows each host, restarted or
not, so a playbook run again over an unhealthy cluster restarts none of its
nodes.  The
wait lasts up to `roll_timeout` seconds, 600 by default (`-e roll_timeout=<s>`
changes it).  When it passes, the deploy stops with `deploy.roll_unhealthy` and
x2diag's verdict, such as `gateway_silent` for a gateway that stopped answering
while its node reads up; the hosts after that one keep their running nodes.  The
playbook restarts no silent gateway: read the verdict, fix the node, and run the
playbook again to go on.  A node of the new release runs beside nodes of the
old one while both speak the message layout the genesis was written in.  A
release of another message layout stops on the first host it reaches, with
`message layout conflict`, and the roll stops there.  A node that does not run starts with the hosts of
step 5 that start at once, before the roll.
The section The gateway diagnostic of the README of x2diag says how x2diag
judges each gateway.

The drives outlive their host's instance, so a host that OpenTofu replaced
keeps them too.

[Upgrade a cluster to a new release](/txt/x2sdk/guides/deploy.md#upgrade-a-cluster-to-a-new-release)
moves a running cluster to a new release's x2sdk container and images, with its
data.

### Pick the container runtime
<a href="#pick-the-container-runtime"></a>

The cluster file's `runtime` picks how a host runs its node and its console,
and `kubelet` is the default; x2topo and the eks target skip the key.  Each runtime starts the containers when the host
boots, and again when one exits:

| runtime   | the host runs                   | a container is     | list them with |
| --------- | ------------------------------- | ------------------ | -------------- |
| `kubelet` | containerd, and a kubelet alone | a static pod       | `sudo crictl ps` |
| `docker`  | Ubuntu's docker.io              | a docker container | `sudo docker ps` |

The key also takes `podman`, and `native`, which runs each node from the
release's unpacked tarball (`-e x2_tarball=<path>`) as a systemd service.

- The kubelet reads its pods from `/etc/kubernetes/manifests`, and needs no API
  server and no CNI, since every pod uses the host's network.  Its API listens
  on loopback alone.  It pulls with the registry login in
  `/var/lib/kubelet/config.json`, since a static pod reads no pull secret.
- `kubex2 -staticpod` prints each pod on the deploy machine.  The node's pod is
  the one kubex2 runs on Kubernetes, with the host's network, instance
  directory and drives ([Deploying a cluster on Amazon EKS](/txt/x2sdk/guides/deploy-eks.md)).
- A pod maps the huge pages that it asks for, so the node's pod asks for the
  pages its node maps, which `x2tune` reserved in the host's pool.  `/etc/sysctl.d/60-x2-hugepages.conf` keeps
  that pool for the next boot, under every runtime.
- Under docker and the kubelet, the node's container runs without a seccomp
  profile, because the node makes user namespaces for its userprocs and their
  default profiles refuse that.  The console keeps the default profile.
- The bench workers run podman: they are the benchmark's clients.

To deploy under another runtime once, give it to the playbook, as in
`-e runtime=docker`.  A host may state a `runtime` of its own, which it keeps, as
in `{name: ui1, runtime: kubelet, ...}`, which stays under the kubelet when
`-e runtime=docker` moves the nodes.
A change of runtime leaves the old runtime's containers running, so remove
those first: the node's ports are taken while they run.  Under the kubelet,
move `/etc/kubernetes/manifests/x2-<cluster>.yaml` out of its directory on each
host; under docker, run `sudo docker rm -f x2-<cluster>` on each host.

### Serve TLS and make the users
<a href="#serve-tls-and-make-the-users"></a>

With `tls` in the cluster file, `deploy.yml` runs `tls.yml`, and copies host
`<h>`'s key, certificate and `ca.crt` to the host, where the node reads them as
`/instance/tls`.

With `users`, `users.yml` has x2cli in node 0's container make each user, and
writes the token that `user -create` prints to
`temp/deploy/<cluster>.users/<user>.token`.  A user that exists keeps its token
file; when the file is missing, `token -create` mints another.  The deploy keeps
the file of a revoked token, so delete the file and deploy again for a new
token.  With `userprocs`, `userprocs.yml` has x2cli in node 0's container make
each userproc the cluster lacks, after the users.

[Serve TLS and make the users](/txt/x2sdk/guides/deploy.md#serve-tls-and-make-the-users)
says where the CA, the keys and the tokens live and how a client logs in.

### Check the Kafka TLS port
<a href="#check-the-kafka-tls-port"></a>

```bash
(cd x2sdk/conf/deploy && ansible-playbook kafka.yml -e cluster=$cluster -e bench=$bench)
```

On a cluster with `tls` and `users`, the playbook logs in to node 0's `kafkas`
port from the bench's first worker, a machine in the cluster's VPC, as a client
there would.  kcat, which it installs on the worker, logs in over
SASL_SSL with SCRAM-SHA-512 with the first user's token, trusts the cluster's
CA, writes one record to a new topic and reads it back.  With `tls.anon: N`,
kcat without a login gets no metadata.  The token reaches the worker in a kcat
config file of mode 0600, which the playbook removes.

### Run a benchmark
<a href="#run-a-benchmark"></a>

[Run a benchmark](/txt/x2sdk/guides/deploy.md#run-a-benchmark) runs the bench
file's benchtests against the cluster, with the line that both targets run.

### Remove the machines
<a href="#remove-the-machines"></a>

Remove the workers alone with `tofu apply -var bench=""` and the other
variables as before.  Remove everything, and check that OpenTofu holds no
resource of the cluster afterwards:

```bash
tofu -chdir=x2sdk/conf/tofu destroy -var cluster=$cluster -var bench=$bench -var admin_cidr=0.0.0.0/32
test -z "$(tofu -chdir=x2sdk/conf/tofu state list)"
```

The destroy deletes the data drives too, and with them every stream the cluster
stored; copy out what you want to keep first.

OpenTofu keeps one state in `x2sdk/conf/tofu`, so it holds one cluster
at a time.  An apply of another cluster replaces the first one's machines.
Destroy a cluster before you apply the next.
