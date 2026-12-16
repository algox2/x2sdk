## Deploying a cluster on AWS
<a href="#deploying-a-cluster-on-aws"></a>

A cluster's file, `x2sdk/conf/cluster/<name>.yaml`, describes its machines and its
nodes ([Describing a cluster](/txt/x2sdk/guides/cluster.md)).  The SDK deploys
the file to AWS along one of two paths, the targets ssh and eks, which
`X2SDK_TARGET` of `x2sdk-deploy` names:

| part             | ssh                                   | eks |
| ---------------- | ------------------------------------- | --- |
| machines         | OpenTofu, root `x2sdk/conf/tofu`      | OpenTofu, root `x2sdk/conf/tofu/eks`, an EKS cluster |
| host preparation | Ansible, over ssh                     | x2tune, at each boot of a host and each start of a node pod |
| genesis          | `x2fs -create`, on the deploy machine | `x2fs -create`, in kubex2's pod |
| nodes            | Ansible, under the file's runtime     | kubex2, a pod per node |
| roll             | `deploy.yml`, one host at a time      | kubex2, one pod at a time |
| TLS and users    | `tls.yml`, `users.yml`                | `tls.yml` into Secrets, kubex2 |
| removal          | `tofu destroy`                        | delete the namespace, `tofu destroy`, delete the volumes |

- ssh ([Deploying a cluster over ssh](/txt/x2sdk/guides/deploy-ssh.md)):
  Ansible logs in to each machine, names its interfaces and makes its
  filesystems, then on each host sizes the huge pages with x2tune and runs the
  node as one x2-server container under the runtime that the file names: the kubelet, docker, podman, or native, a
  program run from the release's unpacked tarball.  A run of `deploy.yml` with a
  new image rolls the nodes, and after each host waits until every node is up
  and every gateway answers.  Pick it to run X2 on EC2 machines with no
  Kubernetes, or under a runtime other than the kubelet.
- eks ([Deploying a cluster on Amazon EKS](/txt/x2sdk/guides/deploy-eks.md)):
  the hosts join an EKS cluster as its nodes.  The controller kubex2 holds the
  cluster as one X2Cluster object, makes the genesis, runs each node as a pod on
  its own host with the host's network, rolls the pods, and makes the users.
  Pick it to run X2 beside other workloads on Kubernetes, and to manage the
  cluster with kubectl.

Both targets read the same cluster file, make the machines at the same
addresses with the same OpenTofu modules, run the same node pod, and run the
same benchmark.  This guide holds the steps that both targets run; each
target's guide holds the steps between the ssh key and the benchmark.  A bench
file, `x2sdk/conf/bench/<name>.yaml`, adds worker machines that run x2bench
against the cluster.

To run X2 on one machine first, start a temporary instance with `x2sup -temp`
([Starting a local X2](/txt/x2sdk/guides/local.md#starting-a-local-x2)).

### Choosing a target
<a href="#choosing-a-target"></a>

The table weighs the two targets on one cluster, the sample `aws-amd64-4` with
its bench file `aws-amd64-4-pub`, deployed to each target in turn from the same
x2-server and x2-ui images in us-east-1.  A bullet per item below links to the
section that explains it.

| item                  | ssh                                     | eks |
| --------------------- | --------------------------------------- | --- |
| tools                 | the x2sdk container                     | the x2sdk container, with kubectl and helm |
| the key's rights      | EC2, ECR pull                           | those, and EKS, IAM, KMS, NAT, Elastic IP |
| AWS resources         | VPC, an instance per machine, ENIs, EBS | those, an EKS control plane, system nodes, a NAT gateway |
| cost per hour         | about $3.0                              | about $3.5 |
| capacity check time   | about 4 min                             | about 4 min |
| machines' time        | about 1.5 min                           | about 17 min |
| deploy time           | about 3.5 min                           | under 1 min |
| benchmark time        | about 4 min                             | about 4 min |
| removal time          | about 5 min                             | about 17 min |
| the whole script      | about 19 min                            | about 43 min |
| node exit             | the runtime starts it again             | the StatefulSet makes the pod again |
| node restart time     | 10 to 15 s                              | 11 to 16 s |
| roll                  | `deploy.yml`, one host at a time        | kubex2, one pod at a time, three nodes or more |
| lost instance         | `tofu apply -replace`, `deploy.yml`     | `tofu apply -replace`, `eks-instance.yml`; the pod waits |
| host replacement time | about 9 min                             | about 1.5 min |
| upgrade               | `deploy.yml` with the new images        | the CRD, `helm upgrade`, the X2Cluster |
| upgrade time          | 5 to 6 min                              | about 4 min |
| node on empty drives  | -                                       | `spec.replace` of the X2Cluster |
| users and TLS         | files on the deploy machine             | Secrets |
| health                | `x2diag gateway`                        | `x2diag gateway`, the X2Cluster's status |
| metrics and alarms    | x2cli, `/metrics`, the console          | the same |
| console               | a UI machine at a public address        | a Service, reached by port-forward |

- tools: every step runs in the x2sdk container
  ([Start the x2sdk container](#start-the-x2sdk-container)); the eks target
  adds kubectl and helm 3.8 or later, which the container holds
  ([Install kubex2](/txt/x2sdk/guides/deploy-eks.md#install-kubex2)).
- the key's rights: step 3 of
  [All the steps in one script](#all-the-steps-in-one-script) lists the actions
  of each target.  The ssh target makes no Elastic IP and no IAM object.
- AWS resources: the ssh target makes a VPC, a subnet per network, an instance
  per host and worker, an interface per address, a gp3 volume per drive and the
  placement groups
  ([Make the machines](/txt/x2sdk/guides/deploy-ssh.md#make-the-machines)).  The
  eks target makes the same machines with the same modules, with no data volume,
  and adds the EKS control plane, a managed group of system nodes (two
  t3.medium), a NAT gateway, an Elastic IP per ctrl address, IAM roles, a KMS
  key and a log group; kubex2's claims make the drives' volumes
  ([The machines and the objects](/txt/x2sdk/guides/deploy-eks.md#the-machines-and-the-objects)).
- cost per hour: the resources above at the AWS price list of us-east-1, on
  demand, while the cluster runs.  The gp3 volumes cost more than the instances
  on both targets, since each asks 16000 IOPS and 1000 MB/s: on the ssh target
  the six c7a.xlarge machines cost about $1.2 an hour and the volumes about
  $1.7; on the eks target the drives' claims cost about $1.2 and the machines'
  root volumes about $0.9.  The eks target adds the control plane ($0.10), the
  system nodes ($0.08) and the NAT gateway ($0.045 and $0.045 per GB).
- capacity check time, machines' time, deploy time, benchmark time, removal
  time, the whole script: the wall time of each step of `x2sdk-deploy`
  ([All the steps in one script](#all-the-steps-in-one-script)).  The machines'
  step of the eks target includes the EKS control plane, which takes 10 to 20
  minutes to make; its deploy time is that of the steps Install kubex2, Deploy
  the cluster and Copy the instance together.
- node exit: a node whose x2sup exits comes back on its host.  On the ssh target
  the runtime starts the container again
  ([Pick the container runtime](/txt/x2sdk/guides/deploy-ssh.md#pick-the-container-runtime));
  on the eks target the node's StatefulSet makes its pod again.  Either way the
  node rejoins with its drives
  ([Take a node out of service](/txt/x2sdk/guides/operate.md#take-a-node-out-of-service)).
- node restart time: from the stop of one node of an idle cluster until
  `x2diag gateway` reads every node up and every gateway answering.  On the ssh
  target one restart in three left the restarted node's gateway silent
  (`gw_silent`) while its node read up, and a second restart of that node
  cleared it.
- roll: a new image restarts one node at a time, each after every node is up and
  every gateway answers.  The ssh roll waits up to `roll_timeout` per host and
  stops with `deploy.roll_unhealthy`
  ([Deploy the cluster](/txt/x2sdk/guides/deploy-ssh.md#deploy-the-cluster)).
  kubex2 rolls only a cluster of three nodes or more, holds the roll while a
  node is unwell, and reports it in the X2Cluster's status
  ([The roll and the gateway check](/txt/x2sdk/guides/deploy-eks.md#the-roll-and-the-gateway-check)).
- lost instance: nothing makes a lost instance again by itself on either target,
  since OpenTofu makes each host as one EC2 instance.  On the ssh target,
  `tofu apply -replace` makes it again with its drives, and `deploy.yml` runs its
  node ([Make the machines](/txt/x2sdk/guides/deploy-ssh.md#make-the-machines)).
  On the eks target, the same apply makes it again with its ENIs and its ctrl
  address's Elastic IP; it joins EKS at boot, and the node's pod, which only
  that host's labels admit, waits until it does
  ([Host networking](/txt/x2sdk/guides/deploy-eks.md#host-networking)).  Then run
  `eks-instance.yml` again, since the new instance has a new host key
  ([Copy the instance](/txt/x2sdk/guides/deploy-eks.md#copy-the-instance)).
- host replacement time: from the `tofu apply -replace` of one host until every
  node is up again.
- upgrade: the new release's x2sdk container takes the old one's OpenTofu state
  and `temp/deploy`, plans the machines, and rolls the nodes onto the new image
  ([Upgrade a cluster to a new release](#upgrade-a-cluster-to-a-new-release)).
- upgrade time: from the start of the new release's container until every node
  runs the new release.  On the ssh target it includes the pull of the 5 GB
  x2sdk image.
- node on empty drives: kubex2 brings a node back with empty drives once per
  token of `spec.replace`, on three nodes or more with csi storage
  ([The X2Cluster](/txt/x2sdk/guides/deploy-eks.md#the-x2cluster)).
- users and TLS: both targets make the CA and the certificates with `tls.yml`
  on the deploy machine.  The ssh target copies each node's files to its host
  and keeps the users' tokens under `temp/deploy`; the eks target stores both
  in Secrets ([Serve TLS and make the users](#serve-tls-and-make-the-users)).
- health: `x2diag gateway` judges each gateway on both targets; kubex2 runs it
  every `-resync` seconds and writes the verdict to the X2Cluster's status,
  which `kubectl -n x2 get x2cluster` shows
  ([Deploy the cluster](/txt/x2sdk/guides/deploy-eks.md#deploy-the-cluster)).
- metrics and alarms: neither target deploys a scraper
  ([Reach the metrics and alarms](#reach-the-metrics-and-alarms)).
- console: [Reach the cluster from outside its VPC](#reach-the-cluster-from-outside-its-vpc).

What the benchmark measured on each target, with `aws-amd64-4-pub`, in MB/s as
x2bench reports it: the writes of each test, and the reads of the two sub1x
tests.  Each figure is one run, and every test ended with no rejected message:

| benchtest         |  ssh |  eks |
| ----------------- | ---: | ---: |
| `ci-pingpong_128` |  286 |  291 |
| `ci-pub_cmt_128`  |  425 |  410 |
| `ci-pub_cmt_3k`   |  690 |  650 |
| `ci-pub_gw_128`   |  827 |  827 |
| `ci-pub_gw_3k`    | 1495 | 1495 |
| `ci-pub_txn_128`  |  827 |  817 |
| `ci-pub_txn_3k`   | 1495 | 1495 |
| `ci-sub1x_cmt`    | 1527 | 1373 |
| `ci-sub1x_txn`    |  749 |  742 |

Both targets run the nodes on the host's network, on the same c7a.xlarge hosts
and addresses, and the eks figures are within 0.90 to 1.02 of the ssh ones.
`ci-pingpong_128` gave a p50 of 4 ms and a p99 of 13 ms on the ssh target.

Each target has limits of its own: OpenTofu's state of a root holds one cluster
([Remove the machines](/txt/x2sdk/guides/deploy-ssh.md#remove-the-machines)), and
the eks target runs no `byoj` userproc, makes no metrics object and runs no
Kafka check ([Limits](/txt/x2sdk/guides/deploy-eks.md#limits)).

### The sample clusters
<a href="#the-sample-clusters"></a>

Each sample cluster has a bench file named after it.  Give the two names to
OpenTofu and to the playbooks as `cluster` and `bench`.  The bench files run
the benchtests of CI: the p samples all of `ci-%`, and `aws-amd64-4` the nine
that CI runs on its AWS cluster of that shape.

| cluster        | bench file         | host type   | nodes | workers | runtime |
| -------------- | ------------------ | ----------- | ----- | ------- | ------- |
| `aws-amd64-4`  | `aws-amd64-4-pub`  | c7a.xlarge  | 4     | 1       | kubelet |
| `aws-amd64-1p` | `aws-amd64-1p-pub` | r8a.4xlarge | 1     | 1       | kubelet |
| `aws-amd64-4p` | `aws-amd64-4p-pub` | r8a.4xlarge | 4     | 2       | kubelet |
| `aws-arm64-1p` | `aws-arm64-1p-pub` | r8g.4xlarge | 1     | 1       | docker |
| `aws-arm64-4p` | `aws-arm64-4p-pub` | r8g.4xlarge | 4     | 2       | kubelet |

The host type is the file's `hostsize`, which OpenTofu makes each machine at.
The runtime is the file's `runtime`, which the ssh target runs the node and the
console under
([Pick the container runtime](/txt/x2sdk/guides/deploy-ssh.md#pick-the-container-runtime));
the eks target runs each node as a pod of kubex2.  The `aws-` clusters run on
EC2, and the steps of either target make them.

A name that ends in p marks a performance cluster.  Its file sets `perf: Y`.
The deploy checks each host against its node, and stops with the numbers when
the host has too few cores or too little memory.

A cluster without the p, `aws-amd64-4`, leaves `perf` at N, in the shape of the
AWS cluster that CI runs its benchtests on.  Its nodes share cores and take
memory as they fill: x2topo gives each node a memmb of about 7 GB, and maps no
huge page for it.  An 8 GB host (`memgb: 8`) runs the nine benchtests of
`aws-amd64-4-pub`: the x2 processes of a host peak near 2.4 GB together, and
at least 5 GB stays available.  The cluster costs about a third of
`aws-amd64-4p`.

Every sample sets `confine: unconfined`, as CI's clusters do, because the
benchtests that run their workers as userprocs on a node need it.  A cluster
that runs other people's userprocs should leave `confine` at its default.  The
bench files of the AWS p samples put their workers on c8a.4xlarge and
c8g.4xlarge, which match a node's network.  To size a cluster of your own from
your workload, see [Sizing a cluster](/txt/x2sdk/guides/sizing.md).

The cost per hour of each AWS sample on the ssh target, at the AWS price list of
us-east-1, on demand, with the instances, the gp3 volumes and the public
addresses:

| cluster        | $ per hour |
| -------------- | ---------: |
| `aws-amd64-4`  |        3.0 |
| `aws-amd64-1p` |        2.9 |
| `aws-amd64-4p` |        8.9 |
| `aws-arm64-1p` |        2.3 |
| `aws-arm64-4p` |        7.0 |

### What you need
<a href="#what-you-need"></a>

- A Linux host with docker or podman, which runs the x2sdk container.  The
  container holds OpenTofu, Ansible, the AWS CLI, and the kubectl and helm of
  the eks target, and every step below runs in it, from the top of the SDK
  tree.
- AWS credentials for OpenTofu: an access key in the env file of
  [step 3 of the script](#all-the-steps-in-one-script), which the container
  reads.  `aws sts get-caller-identity` shows which account and user you are.
- The x2-server image in a registry that the machines can pull from.
  `ghcr.io/algox2` takes no login.  For a registry of your own that requires
  one, put a user and token in the env file
  ([step 2 of the script](#all-the-steps-in-one-script)); each machine logs in
  with it.  For an image in ECR, the machines need no login of yours: on the
  ssh target the deploy logs each machine in with a token that it makes from
  your key, and on the eks target each host pulls with its own IAM role through
  the kubelet's ECR credential provider.
- A cluster file whose instance type, node count and drives fit the workload
  ([Sizing a cluster](/txt/x2sdk/guides/sizing.md)), or one of the samples.

### Start the x2sdk container
<a href="#start-the-x2sdk-container"></a>

Start the x2sdk image of a release with an env file that holds your AWS key,
and the registry login of the machines if their registry requires one (see
[All the steps in one script](#all-the-steps-in-one-script) for its form), and
open a shell in it.  These lines run your own docker, which pulls from
`ghcr.io/algox2` with no login.  For an ECR registry, log it in first with the
first line here.  `sudo docker login` writes root's credentials, which your
docker never sends, and the pull then fails with `no basic auth credentials`.

```bash
aws ecr get-login-password --region <region> | docker login --username AWS --password-stdin <registry>
docker run -d --name x2sdk-deploy --network host --env-file <env file> <registry>/x2sdk:<version> sleep infinity
docker exec -it -w /x2sdk x2sdk-deploy bash
```

In the shell, name the cluster, its bench file and the images.  Every step
below reads these four variables:

```bash
cluster=aws-amd64-4
bench=$cluster-pub
server=<registry>/x2-server:<version>
ui=<registry>/x2-ui:<version>
```

### Make the ssh key and check the capacity
<a href="#make-the-ssh-key-and-check-the-capacity"></a>

Make the ssh key that OpenTofu gives the machines, and that Ansible and the
benchmark log in with as `ubuntu`:

```bash
test -f ~/.ssh/id_ed25519 || ssh-keygen -q -t ed25519 -N "" -f ~/.ssh/id_ed25519
```

All machines go in one availability zone, in a placement group with the
cluster strategy, which puts them close together on the network.  That group
sits inside a group with the precision-time strategy, which puts the machines
on hardware with the AWS PTP clock.  OpenTofu makes the cluster group with the
aws cli, since the AWS provider cannot give a group a parent, and deletes it
with the machines.  EC2 checks capacity only when an instance starts, so check
before you make the machines:

```bash
x2sdk/conf/tofu/capacity.sh $cluster $bench | tee /tmp/capacity.out
sed -n 's/^zones that can start every machine: *//p' /tmp/capacity.out | awk '{print $1}' | grep -v '^none$' > /tmp/az
```

The script reserves every machine of the two files in such a pair of groups,
zone by zone, cancels each reservation at once, and prints the zones that can start
them all.  The second line keeps the first of them in `/tmp/az`.

Coming soon: deploying a cluster across several availability zones.

### Deploy on a target
<a href="#deploy-on-a-target"></a>

Go on with the guide of the target:

- [Deploying a cluster over ssh](/txt/x2sdk/guides/deploy-ssh.md): make the
  machines with the reference root, deploy with `deploy.yml`, serve TLS, check
  the Kafka TLS port, and remove the machines.
- [Deploying a cluster on Amazon EKS](/txt/x2sdk/guides/deploy-eks.md): make the
  machines and the EKS cluster, install kubex2, deploy the X2Cluster, copy its
  instance, and remove the cluster.

Both guides then come back to the steps below: reach the cluster, read its
metrics, serve TLS, run a benchmark, and upgrade the cluster to a new release.

### Reach the cluster from outside its VPC
<a href="#reach-the-cluster-from-outside-its-vpc"></a>

On both targets each host's ctrl address has a public address, and the range of
`admin_cidr` reaches every port there: OpenTofu's `hosts` module gives the
instance a public IP where ctrl is its primary interface (the reference root),
and an Elastic IP on the ctrl ENI where it is not (the EKS root), which a
replaced instance keeps.  `tofu output machines` gives each host's `public_ip`,
from `x2sdk/conf/tofu` or `x2sdk/conf/tofu/eks`.  The int and ext addresses have
no public address, and from outside the VPC a ctrl address answers only at its
public address.

- x2cli: the ctrl gateway serves no TLS, so x2cli reaches it through an ssh
  tunnel to the host's public address, the line `deploy.yml` prints.  On the eks
  target, `eks-instance.yml` writes the instance and `known_hosts` to the same
  place, so the same line applies there.  The port is the x2-ctrl gateway's,
  21001 on `aws-amd64-4` (`echo 'gwport %-ctrl-%' | x2cli -r` lists it):

  ```bash
  ssh -o UserKnownHostsFile=temp/deploy/$cluster/known_hosts -o StrictHostKeyChecking=yes -f -N \
      -L 127.0.0.1:21001:<ctrl address>:21001 ubuntu@<public_ip>
  X2INITDIR=temp/deploy/$cluster x2cli -gw:127.0.0.1:21001 -env:$cluster -r
  ```

- The console: on the ssh target, at the UI host's public address, port
  `ui_port` (`tofu output console`).  On the eks target it runs on the pod
  network: forward its Service
  ([The console](/txt/x2sdk/guides/deploy-eks.md#the-console)).

The kit makes no route and no load balancer for a client in another network,
such as an app in another VPC.  A Kafka client needs a route to each node's ext
address, since a Metadata answer names each broker there.

### Reach the metrics and alarms
<a href="#reach-the-metrics-and-alarms"></a>

A deployed cluster serves its metrics and alarms in three places, each reached
from the VPC and `admin_cidr` as every port is:

- x2cli, through the tunnel of
  [Reach the cluster from outside its VPC](#reach-the-cluster-from-outside-its-vpc):
  `alarm` lists the active alarms.

  ```bash
  echo 'alarm' | X2INITDIR=temp/deploy/$cluster x2cli -gw:127.0.0.1:21001 -env:$cluster -r
  ```

- `GET /metrics` on the HTTP port of a gateway, for a Prometheus scraper: each
  node answers for itself, at its address, on port 21003 on `aws-amd64-4`
  (`portbase: 21000`; `echo 'gwport %http%' | x2cli -r` lists them).  A request
  with no token sees the totals alone; the full page takes a token that reads
  `/sys/cap/metric`.  From outside the VPC, ask the node's public address:

  ```bash
  curl -s http://<node address>:21003/metrics | head
  ```

- The console, on the ssh target at `http://<ui address>:3000` (`x2ui_port`), and
  on the eks target through its Service.

The kit deploys no Prometheus, Grafana or alert rules.
[Monitoring a cluster](/txt/x2sdk/guides/monitoring.md) gives the scrape
configuration, the scraper's token, every metric and the alarms.

Coming soon: a monitoring kit that deploys a scraper, dashboards and alert rules.

### Serve TLS and make the users
<a href="#serve-tls-and-make-the-users"></a>

With `tls` in the cluster file
([Serve TLS and name the users](/txt/x2sdk/guides/cluster.md#serve-tls-and-name-the-users)),
`tls.yml` makes the cluster's CA and a key and certificate for each node on the
machine that runs the deploy, with Ansible's community.crypto collection:

| path                            | holds                                     | reaches |
| ------------------------------- | ----------------------------------------- | ------- |
| `temp/deploy/<cluster>.ca/`     | `ca.key`, `ca.crt`                        | no host |
| `temp/deploy/<cluster>.tls/<h>` | host `<h>`'s `x2.key`, `x2.crt`, `ca.crt` | host `<h>`'s node alone, as `/instance/tls` |

The ssh target copies host `<h>`'s three files to the host, and the eks target
stores them in the Secret `<cluster>-tls-<h>`, which the node pod mounts
read-only.  Each deploy run issues a certificate again when it is missing, names
other addresses or expires within 30 days, and copies it to the host or the
Secret.  A gateway reads its certificate when it starts, so a node serves a new
certificate from its next restart.

Each node runs `x2sup -tlsconf:instance` (`instanceanon` with `tls.anon:Y`), whose
`x2db.tlsconf` row names those files.  A client trusts the cluster with
`ca.crt`, and logs in with a user's token over SASL_SSL: the token's id, up to
its dot, is the SCRAM username, and the rest is the password.

```
kcat -b <host>:<kafkas port> -X security.protocol=SASL_SSL -X sasl.mechanism=SCRAM-SHA-512 \
     -X sasl.username=<token id> -X sasl.password=<token secret> \
     -X ssl.ca.location=temp/deploy/<cluster>.ca/ca.crt -L
```

The OpenTelemetry Collector's kafka exporter and ClickHouse's Kafka tables take
the same three settings.  The Collector's exporter:

```yaml
kafka:
  brokers: ["<host>:<kafkas port>"]
  tls: {ca_file: /path/to/ca.crt}
  auth:
    sasl: {username: <token id>, password: <token secret>, mechanism: SCRAM-SHA-512}
```

ClickHouse reads them from the `kafka` section of its server config, which it
hands to librdkafka; a Kafka table names the broker, topic, group and format:

```xml
<kafka>
  <security_protocol>sasl_ssl</security_protocol>
  <sasl_mechanism>SCRAM-SHA-512</sasl_mechanism>
  <sasl_username>token id</sasl_username>
  <sasl_password>token secret</sasl_password>
  <ssl_ca_location>/path/to/ca.crt</ssl_ca_location>
</kafka>
```

Step kafka_scram of the x2test tls.func runs kcat, the Collector and ClickHouse this way.

A deploy keeps the CA.  Keep `ca.key` as you keep the root token: whoever holds
it can sign a certificate every client of the cluster trusts.

With `users`, the deploy makes each user and keeps its token: the ssh target in
`temp/deploy/<cluster>.users/<user>.token` on the machine that runs the deploy
([Serve TLS and make the users](/txt/x2sdk/guides/deploy-ssh.md#serve-tls-and-make-the-users)),
the eks target in the Secret `<cluster>-user-<user>`
([Serve TLS and make the users](/txt/x2sdk/guides/deploy-eks.md#serve-tls-and-make-the-users)).
A token works until `token -del` revokes it; the revoke also ends its SCRAM
login.
[Securing a cluster](/txt/x2sdk/guides/security.md) grants the users their
directories and streams.

With `userprocs`, the deploy has x2cli in node 0 make each userproc the cluster
lacks, after the users, so a userproc may run as one of them.  `apps` puts their programs on
every node ([Put programs on the nodes and declare userprocs](/txt/x2sdk/guides/cluster.md#put-programs-on-the-nodes-and-declare-userprocs)).

### Run a benchmark
<a href="#run-a-benchmark"></a>

```bash
(cd x2sdk/conf/deploy && ansible-playbook bench.yml -e cluster=$cluster -e bench=$bench -e x2_image=$server)
```

x2bench runs locally and starts each worker over ssh, at its public address,
checking the worker's key against the instance's `known_hosts`
(`-knownhosts`).  It reaches the first node's gateway through an ssh tunnel
that the playbook opens from a local port free at the run's start, so a tunnel
of your own to the same gateway stays up beside it.  The playbook gets each
worker machine ready for that:

1. Check that `known_hosts` holds each worker's key, and stop with
   `bench.no_hostkey` when one is missing: the workers came after the last run
   of `deploy.yml` (`eks-instance.yml` on EKS), which writes the keys.  Then
   write the instance's `data/atfdb/benchhost.ssim`, one row per worker.
2. On each worker, run the x2-server image as a container of the bench file's
   `user`.
3. Force that user's login with your key into the container.

So x2bench's ssh lands in the container's release, and the worker runs there.

x2bench logs in as the user `bench`, which a new instance holds disabled, so
the playbook enables it with `x2cli -r`.  It then runs the bench file's
`benchtest` and prints the report.
Ansible prints it when the last test ends.  To watch each test as it
finishes, follow the log that x2bench writes beside the instance:

```bash
tail -f temp/deploy/$cluster/bench.log
```

Four `-e` variables shape one run, and each defaults to the bench file or the
benchtest:

| variable           | what it sets |
| ------------------ | ------------ |
| `benchtest=<regx>` | the benchtests to run, in place of the file's `benchtest` |
| `workers=<w1,...>` | the workers that get a `benchhost` row, in place of the file's `workers` |
| `acklevel=<n>`     | x2bench `-acklevel`, the level each reader fetches at; 1 |
| `nmsg=<n>`         | x2bench `-nmsg`, the messages each benchtest writes, in place of its own count |

x2bench deals the workers round-robin over the `benchhost` rows, so
`-e workers=w1` puts every worker on `w1`.  A latency test then stamps and
times each message on one clock.

To measure your own workload, to read the report, and for what the samples
measured, see [Measuring a cluster's performance](/txt/x2sdk/guides/performance.md).
For the settings that move each figure, and the runs that measure them, see
[Tuning a cluster](/txt/x2sdk/guides/tuning.md).

### Upgrade a cluster to a new release
<a href="#upgrade-a-cluster-to-a-new-release"></a>

An upgrade moves a running cluster to the images of a newer release and keeps
its data: the genesis, the streams on the drives, and the users with their
tokens.  The nodes restart onto the new image one at a time, each after every
node is up and every gateway answers: on the ssh target `deploy.yml` rolls them
([Deploy the cluster](/txt/x2sdk/guides/deploy-ssh.md#deploy-the-cluster)), on
the eks target kubex2
([The roll and the gateway check](/txt/x2sdk/guides/deploy-eks.md#the-roll-and-the-gateway-check)).
A release of another message layout stops on the first node it reaches with
`message layout conflict`, and the other nodes keep the old release.

The cluster's state lives in the x2sdk container that deployed it, whether it
runs or has stopped: each OpenTofu root keeps its state in `terraform.tfstate`
in the root's directory, and `temp/deploy` holds the instance with its genesis,
CA, tokens and `known_hosts`, and the files the playbooks read.  The container
also holds the ssh key, whose public half each machine's key pair holds, and
`/tmp/az`.  Step 2 copies them into the new release's container, with a
cluster file and bench file of your own, which the new release's image lacks.

WARNING: a container without the old `temp/deploy` makes a new genesis on the
deploy machine, whose tokens the running cluster does not know, and one without
the old state plans a second set of machines.

The new release's x2topo fits the nodes of each host within the RAM that the
cluster file states as `memgb`, in GiB beside `hostsize`, and refuses a file
that states none (`x2topo.hostram`).  The sample files state it.  Before step 7, add `memgb`,
the host type's RAM, to a cluster file of your own: `memgb: 8` for a
c7a.xlarge.  Without it the upgrade stops and the nodes run on, on the old
release: on the ssh target `deploy.yml` stops at its first x2topo run on the
deploy machine, before it reaches a host; on the eks target the new release's
kubex2 sets `PlanRefused` on the X2Cluster as soon as it runs, and changes no
node pod.

1. On the host, give the old container another name:

   ```bash
   docker rename x2sdk-deploy x2sdk-old
   ```

   Then start the new release's container with the `docker run` line of
   [Start the x2sdk container](#start-the-x2sdk-container), with the new
   `<version>`.

2. Copy the state from the old container into the new one: run the `state=`
   line of your target, and the `own=` line when the cluster file is your own,
   with its name and that of its bench file; the new release carries the
   sample files.  Then run the rest:

   ```bash
   state=/x2sdk/x2sdk/conf/tofu/terraform.tfstate                        # ssh
   state="/x2sdk/x2sdk/conf/tofu/eks/terraform.tfstate /tmp/x2tune.ssim"  # eks
   own="/x2sdk/x2sdk/conf/cluster/mycluster.yaml /x2sdk/x2sdk/conf/bench/mycluster-pub.yaml"
   docker exec x2sdk-deploy mkdir -p /x2sdk/temp
   for path in /x2sdk/temp/deploy /root/.ssh /tmp/az $state $own; do
       docker cp x2sdk-old:$path - | docker cp - x2sdk-deploy:$(dirname $path)
   done
   ```

   Keep `x2sdk-old` until the upgrade is done.
3. Open the shell with the `docker exec` line of
   [Start the x2sdk container](#start-the-x2sdk-container), and set its four
   variables to the new release's images.
4. Plan the machines with the new release's OpenTofu root.  On the ssh target:

   ```bash
   root=x2sdk/conf/tofu
   tofu -chdir=$root init
   tofu -chdir=$root plan -out=upgrade.tfplan -var cluster=$cluster -var bench=$bench -var az=$(cat /tmp/az) \
       -var admin_cidr=$(curl -sf https://checkip.amazonaws.com)/32
   ```

   On the eks target, `image` stays the one the machines were made with, which
   the X2Cluster names: each host's boot script names it, and a new one replaces
   every host, and so does a new `x2tune_ssim`, which is why it stays the rows
   that step 2 copied.  The nodes get the new image from the X2Cluster in step 7:

   ```bash
   root=x2sdk/conf/tofu/eks
   old=$(jq -r .spec.image.server temp/deploy/$cluster.x2cluster.json)
   tofu -chdir=$root init
   tofu -chdir=$root plan -out=upgrade.tfplan -var cluster=$cluster -var bench=$bench -var azs="[\"$(cat /tmp/az)\"]" -var image=$old \
       -var x2tune_ssim="$(cat /tmp/x2tune.ssim)" -var public_key=~/.ssh/id_ed25519.pub \
       -var admin_cidr=$(curl -sf https://checkip.amazonaws.com)/32
   ```

   `admin_cidr` is this host's address, as when the machines were made; another
   address changes the security groups in place, and the old one loses access.
5. List each instance, ENI, Elastic IP, data volume and EKS cluster that the
   plan deletes or replaces, and each attachment of an ENI or volume it deletes:

   ```bash
   tofu -chdir=$root show -json upgrade.tfplan | jq -r '(.resource_changes // [])[]
       | select(.type | test("^aws_(instance|network_interface|network_interface_attachment|eip|ebs_volume|volume_attachment|eks_cluster)$"))
       | select(.change.actions | index("delete")) | "\(.change.actions | join(",")) \(.address)"'
   ```

   It prints nothing for a plan that keeps them all.  Any line stops the
   upgrade, since such a change loses a node's drives or addresses: apply
   nothing, and the cluster runs on as it is, with the old container.
6. Apply the plan:

   ```bash
   tofu -chdir=$root apply upgrade.tfplan
   ```

7. Roll the nodes onto the new release:
   - ssh: write OpenTofu's output with the second block of
     [Make the machines](/txt/x2sdk/guides/deploy-ssh.md#make-the-machines),
     then run the block of
     [Deploy the cluster](/txt/x2sdk/guides/deploy-ssh.md#deploy-the-cluster).
     `deploy.yml` finds the instance in `temp/deploy`, makes no genesis, and
     rolls the hosts onto the new `x2_image`.

     x2tune sizes each host's huge-page pool to the pages its nodes map.  It
     lowers the pool only while no process on the host maps a huge page, so a
     host keeps the old release's pool until its old node stops.  The roll
     therefore runs x2tune on each host after the old node stops and before the
     new node starts.  If the pool and the new nodes' memory together exceed the
     host's RAM because a process still maps huge pages there, x2tune refuses
     with x2tune.mem_short and the upgrade stops.  The message names the pool's
     pages, the pages in use and the pages the nodes need.  Stop that process,
     then run the upgrade again.  Until then that host's node stays stopped.
   - eks: run the block of
     [Install kubex2](/txt/x2sdk/guides/deploy-eks.md#install-kubex2), which
     applies the new release's CRD and moves kubex2 to the new image, then the
     block of [Deploy the cluster](/txt/x2sdk/guides/deploy-eks.md#deploy-the-cluster),
     which writes the new image into the X2Cluster's `spec.image.server`.
     kubex2 finds the `<cluster>-genesis` Secret, makes no genesis, and rolls
     the node pods.  The playbook's wait for every node up can pass on the old
     pods before the roll starts: the roll is done when the X2Cluster's
     condition `Rolled` reads True and its phase `Ready`.

     The roll deletes one node pod at a time, and the new pod's init container
     `tune` runs the new release's x2tune on its host under the host's
     containerd, after the old node stops and before the new node starts, with
     the rule above.  On x2tune.mem_short the pod stays in its init phase, the
     roll waits, and the X2Cluster's condition `Rolled` names x2tune's message.
     Stop the process that maps huge pages on that host: the kubelet runs the
     init container again, with a growing delay, and the roll goes on once it
     passes.  Until then that host's node stays stopped.
8. Remove the old container:

   ```bash
   docker rm -f x2sdk-old
   ```

The upgrade of `aws-amd64-4` takes 5 to 6 minutes on the ssh target, about 4
of them for the roll of four hosts, and about 4 minutes on the eks target, about
1 of them for the roll of four pods.

The steps move a cluster between two releases built from this tree.  An
upgrade from a published `sdk-*` release, whose message layout may differ, has
no guide.

### All the steps in one script
<a href="#all-the-steps-in-one-script"></a>

`x2sdk/bin/x2sdk-deploy` runs one target's path on one host: it starts the
x2sdk image of a release, makes the machines, deploys the cluster from the
x2-server image of the same release, runs the benchtests of its bench file, and
removes the machines on every exit.  It runs the lines of this guide and the
target's guide as they stand: the comptest `x2sdk.DeployGuide` fails when a
step's lines in the script differ from the guides'.  It answers OpenTofu's
questions through the environment, with `TF_INPUT=0` and `-auto-approve` in `TF_CLI_ARGS_apply` and `TF_CLI_ARGS_destroy`.

```bash
x2sdk/bin/x2sdk-deploy <version> aws-amd64-4 <env file>
```

`X2SDK_TARGET` in the script's environment picks the target.  Any other value
than `ssh` or `eks` stops the script with `x2sdk-deploy.target` before it starts
the container.  The same cluster file deploys to either target:

```
X2SDK_TARGET=eks x2sdk/bin/x2sdk-deploy <version> aws-amd64-4 <env file>
```

It runs these steps, each from the guide that the second column names:

| step                                    | guide         | ssh | eks |
| --------------------------------------- | ------------- | --- | --- |
| Start the x2sdk container               | deploy.md     | Y   | Y |
| Make the ssh key and check the capacity | deploy.md     | Y   | Y |
| Make the machines                       | deploy-ssh.md | Y   |  |
| Deploy the cluster                      | deploy-ssh.md | Y   |  |
| Check the Kafka TLS port                | deploy-ssh.md | Y   |  |
| Make the machines and the EKS cluster   | deploy-eks.md |     | Y |
| Install kubex2                          | deploy-eks.md |     | Y |
| Deploy the cluster                      | deploy-eks.md |     | Y |
| Copy the instance                       | deploy-eks.md |     | Y |
| Run a benchmark                         | deploy.md     | Y   | Y |
| Remove the machines                     | deploy-ssh.md | Y   |  |
| Remove the cluster                      | deploy-eks.md |     | Y |

The script serves TLS and makes the users only for a cluster file with `tls`
and `users`, such as `aws-amd64-1p`.  It runs none of these steps of the guides,
which a person runs by hand against a deployed cluster:

- on both targets: Reach the cluster from outside its VPC (the ssh tunnel,
  x2cli, the console), Reach the metrics and alarms, and Upgrade a cluster to a
  new release;
- on the ssh target: Pick the container runtime with another runtime than the
  file's, the roll of a run of `deploy.yml` with a new image, the replacement of
  an instance with `tofu apply -replace`, the access rows of an older instance,
  and the removal of the workers alone;
- on the eks target: the roll of a changed X2Cluster, `kubectl -n x2 get
  x2cluster`, and the console's Service.

The images come from the registry that `X2SDK_REGISTRY` names, by default
`ghcr.io/algox2`, where the SDK releases are published:

| image                            | role |
| -------------------------------- | ---- |
| `<registry>/x2sdk:<version>`     | the container the deploy runs in |
| `<registry>/x2-server:<version>` | the cluster's nodes |
| `<registry>/x2-ui:<version>`     | the console, on a cluster with a ui host |

The script holds no credential.  Provide these before you run it:

1. A Linux host with docker or podman, and a user who may run it with sudo and
   no password.  The script takes podman when the host has it, docker
   otherwise, or the tool that `X2SDK_RUNTIME` names.  The host must reach the
   internet.
2. `ghcr.io/algox2` takes no login, and with it this step is empty.  For a
   registry of your own that requires a login, such as a private mirror, log
   the host's `sudo docker` or `sudo podman` in to it, and give the
   cluster's hosts a login in the env file of step 3:

   ```
   X2SDK_REGISTRY_USER=<user>
   X2SDK_REGISTRY_TOKEN=<token>
   ```

   Every host logs in with them.  Give the hosts a token of their own that can
   only read the registry.  When the registry refuses an anonymous pull and the
   env file gives no login, the deploy stops with `deploy.registry_login`
   before a host pulls anything.  For ECR:

   ```bash
   aws ecr get-login-password --region <region> |
     sudo docker login --username AWS --password-stdin <registry>
   ```

   The cluster's hosts need neither line for an ECR registry: on the ssh target
   the deploy logs them in with a token that it makes from the key of step 3,
   and on the eks target each host pulls with its IAM role through the
   kubelet's ECR credential provider.
3. Put an AWS access key in the env file, readable only by you:

   ```
   AWS_ACCESS_KEY_ID=<key id>
   AWS_SECRET_ACCESS_KEY=<secret>
   AWS_DEFAULT_REGION=us-east-1
   ```

   The script passes the file to the container and deletes it.  On either
   target the key needs:

   - every EC2 Describe action, and `ec2:GetInstanceUefiData`;
   - the creates of the cluster's resources: VPC, subnet, internet gateway, route
     table, security group, network interface, volume, placement group, capacity
     reservation, key pair and `RunInstances`, with `CreateTags` in them;
   - the changes and deletes of those resources.  Each resource the deploy makes
     has a `Name` tag that starts with the cluster's name, so a policy can limit
     these actions to that prefix, such as `aws-*` for the samples; an
     instance's root volume and primary interface carry no `Name` tag;
   - for an ECR registry, `ecr:GetAuthorizationToken` and image pull from its
     `x2sdk`, `x2-server` and `x2-ui` repositories.

   The ssh target needs nothing more.  It makes no Elastic IP: ctrl is each
   instance's primary interface and takes the instance's public IP.  The eks
   target needs, beyond that, the creates, changes and deletes of every resource
   of `x2sdk/conf/tofu/eks`:

   - the EKS cluster with its managed node group, add-ons, access entries and pod
     identity associations, and the node group's launch template;
   - the NAT gateway and the Elastic IPs: the NAT gateway's, and each host's ctrl
     address, which sits on an ENI;
   - the IAM roles, policies and instance profile, with `iam:PassRole` on the
     roles;
   - the KMS key and alias that encrypt the cluster's secrets, and the
     CloudWatch Logs group of its control plane, which the community EKS module
     makes;
   - `ec2:DeleteVolume` for the drives' volumes.

The script prints one `x2sdk-deploy.step` row per step and then
`x2sdk-deploy.summary`, which names the target and says `ok:Y` when every step
passed.

### Example: aws-amd64-4
<a href="#example-aws-amd64-4"></a>

The capacity check of `aws-amd64-4` and its bench file, before OpenTofu made
anything:

```
$ x2sdk/conf/tofu/capacity.sh aws-amd64-4 aws-amd64-4-pub
us-east-1a  6 x c7a.xlarge  can start
us-east-1b  6 x c7a.xlarge  can start
us-east-1c  6 x c7a.xlarge  can start
us-east-1d  6 x c7a.xlarge  can start
us-east-1e  6 x c7a.xlarge  refused: The requested configuration is currently not supported. ...
us-east-1f  6 x c7a.xlarge  can start
zones that can start every machine: us-east-1a us-east-1b us-east-1c us-east-1d us-east-1f
```

The public addresses below are replaced with documentation addresses.
The last lines of `deploy.yml` for `aws-amd64-4`:

```
"msg": "Connect with: ssh -o UserKnownHostsFile=/x2sdk/temp/deploy/aws-amd64-4/known_hosts -o StrictHostKeyChecking=yes -f -N -L 127.0.0.1:21001:10.20.1.11:21001 ubuntu@203.0.113.11; X2INITDIR=/x2sdk/temp/deploy/aws-amd64-4 x2cli -gw:127.0.0.1:21001 -env:aws-amd64-4 -r"
"msg": "Connect with: ssh -o UserKnownHostsFile=/x2sdk/temp/deploy/aws-amd64-4/known_hosts -o StrictHostKeyChecking=yes -f -N -L 127.0.0.1:21001:10.20.1.12:21001 ubuntu@203.0.113.12; X2INITDIR=/x2sdk/temp/deploy/aws-amd64-4 x2cli -gw:127.0.0.1:21001 -env:aws-amd64-4 -r"
"msg": "Connect with: ssh -o UserKnownHostsFile=/x2sdk/temp/deploy/aws-amd64-4/known_hosts -o StrictHostKeyChecking=yes -f -N -L 127.0.0.1:21001:10.20.1.13:21001 ubuntu@203.0.113.13; X2INITDIR=/x2sdk/temp/deploy/aws-amd64-4 x2cli -gw:127.0.0.1:21001 -env:aws-amd64-4 -r"
"msg": "Connect with: ssh -o UserKnownHostsFile=/x2sdk/temp/deploy/aws-amd64-4/known_hosts -o StrictHostKeyChecking=yes -f -N -L 127.0.0.1:21001:10.20.1.14:21001 ubuntu@203.0.113.14; X2INITDIR=/x2sdk/temp/deploy/aws-amd64-4 x2cli -gw:127.0.0.1:21001 -env:aws-amd64-4 -r"
"msg": "Open the console at http://203.0.113.30:3000, and sign in on its connect dashboard with the ui token, which x2cfg -initdir:/x2sdk/temp/deploy/aws-amd64-4 -token -user:ui prints"
"msg": "Tokens: x2cfg -initdir:/x2sdk/temp/deploy/aws-amd64-4 -token"
```

What `bench.yml` measured with each sample's bench file, in MB/s, is in
[Throughput](/txt/x2sdk/guides/performance.md#throughput).
