## Deploying a cluster on AWS
<a href="#deploying-a-cluster-on-aws"></a>

A cluster's file, `x2sdk/conf/cluster/<name>.yaml`, describes its machines and its
nodes ([Describing a cluster](/txt/x2sdk/guides/cluster.md)).  Two tools turn
the file into a running cluster.  Terraform makes the machines the file names,
at the addresses it gives.  Ansible prepares each machine and runs each node as
one x2-server container, under the container runtime that the file names: the
kubelet, docker or podman.  A bench file, `x2sdk/conf/bench/<name>.yaml`, adds worker
machines that run x2bench against the cluster.

To run X2 on one machine first, start a temporary instance with `x2sup -temp`
([Starting a local X2](/txt/x2sdk/guides/local.md#starting-a-local-x2)).

### The sample clusters
<a href="#the-sample-clusters"></a>

Each sample cluster has a bench file named after it.  Give the two names to
Terraform and to the playbooks as `cluster` and `bench`.  The bench files run
the benchtests of CI: the p samples all of `ci-%`, and `aws-amd64-4` the nine
that CI runs on its AWS cluster of that shape.

| cluster        | bench file         | host type      | nodes | workers | runtime |
| -------------- | ------------------ | -------------- | ----- | ------- | ------- |
| `aws-amd64-4`  | `aws-amd64-4-pub`  | c7a.xlarge     | 4     | 1       | kubelet |
| `aws-amd64-1p` | `aws-amd64-1p-pub` | r8a.4xlarge    | 1     | 1       | kubelet |
| `aws-amd64-4p` | `aws-amd64-4p-pub` | r8a.4xlarge    | 4     | 2       | kubelet |
| `aws-arm64-1p` | `aws-arm64-1p-pub` | r8g.4xlarge    | 1     | 1       | docker |
| `aws-arm64-4p` | `aws-arm64-4p-pub` | r8g.4xlarge    | 4     | 2       | kubelet |
| `lat-amd64-4p` | `lat-amd64-4p-pub` | f4.metal.small | 4     | 2       | kubelet |

The host type is the file's `hostsize`, which Terraform makes each machine at.
The runtime is the file's `runtime`, which the playbook runs the node and the
console under ([Pick the container runtime](#pick-the-container-runtime)).
The `aws-` clusters run on EC2, and the steps below make them.  `lat-amd64-4p`
describes Latitude bare-metal hosts, which you make outside Terraform.

A name that ends in p marks a performance cluster.  Its file sets `perf: Y`.
Each node then takes dedicated cores and huge-page memory when it starts.
A node of `aws-amd64-4p` takes about 36 GB, so it runs on a host with 16 cores
and 128 GB.  The host keeps six cores for the system.  The deploy checks
each host of a p cluster against its node, and stops with the numbers when the
host has too few cores or too little memory.

A cluster without the p, `aws-amd64-4`, leaves `perf` at N, in the shape of the
AWS cluster that CI runs its benchtests on.  Its nodes share cores and take
memory as they fill, so the node's memmb of about 15 GB is a ceiling.  An 8 GB
host serves the CI benchtests.  The cluster costs a fraction of a p cluster and
moves less: a node that idles adds latency to the next request, and a burst
waits for its turn on a core.

Every sample sets `confine: unconfined`, as CI's clusters do, because the
benchtests that run their workers as userprocs on a node need it.  A cluster
that runs other people's userprocs should leave `confine` at its default.  The
bench files of the AWS p samples put their workers on c8a.4xlarge and
c8g.4xlarge, which match a node's network.

### What you need
<a href="#what-you-need"></a>

- A Linux host with docker or podman, which runs the x2sdk container.  The
  container holds Terraform, Ansible and the AWS CLI, and every step below
  runs in it, from the top of the SDK tree.  On your own machine,
  `sudo bin/x2sdk-prereq` installs the same tools, and the steps run from the
  top of the SDK clone.
- AWS credentials for Terraform.  The AWS provider takes them as the AWS CLI
  does: `AWS_PROFILE` names a profile in `~/.aws/config`, such as one that
  `aws sso login --profile <name>` signed in; `AWS_ACCESS_KEY_ID` and
  `AWS_SECRET_ACCESS_KEY` give a key; on an EC2 instance, the instance role
  serves.  `aws sts get-caller-identity` shows which account you are in.
- The x2-server image in a registry that the machines can pull from.  For an
  image in ECR, each machine logs in with a token that the AWS CLI makes from
  your credentials.

### Start the x2sdk container
<a href="#start-the-x2sdk-container"></a>

Start the x2sdk image of a release with an env file that holds your AWS key
(see [All the steps in one script](#all-the-steps-in-one-script) for its
form), and open a shell in it:

```bash
docker run -d --name x2sdk-deploy --network host --env-file <env file> <registry>/x2sdk:<version> sleep infinity
docker exec -it -w /x2sdk x2sdk-deploy bash
```

In the shell, name the cluster, its bench file and the images.  Every step
below reads these four variables:

```bash
cluster=aws-amd64-4p
bench=$cluster-pub
server=<registry>/x2-server:<version>
ui=<registry>/x2-ui:<version>
```

Make the ssh key that Terraform gives the machines, and that Ansible logs in
with as `ubuntu`:

```bash
test -f ~/.ssh/id_ed25519 || ssh-keygen -q -t ed25519 -N "" -f ~/.ssh/id_ed25519
```

### Make the machines
<a href="#make-the-machines"></a>

All machines go in one availability zone, and in one placement group with the
precision-time strategy, which puts them on hardware with the AWS PTP clock.
EC2 checks capacity only when an instance starts, and a resize stops the
instance first, so check before you make or resize the machines:

```bash
x2sdk/conf/terraform/capacity.sh $cluster $bench | tee /tmp/capacity.out
sed -n 's/^zones that can start every machine: *//p' /tmp/capacity.out | awk '{print $1}' | grep -v '^none$' > /tmp/az
```

The script reserves every machine of the two files in such a group, zone by
zone, cancels each reservation at once, and prints the zones that can start
them all.  The second line keeps the first of them in `/tmp/az`.

Run Terraform in that zone.  `admin_cidr` is the range that reaches the
machines, here the address of this host:

```bash
terraform -chdir=x2sdk/conf/terraform init
terraform -chdir=x2sdk/conf/terraform apply -var cluster=$cluster -var bench=$bench -var az=$(cat /tmp/az) \
    -var admin_cidr=$(curl -sf https://checkip.amazonaws.com)/32
```

Write Terraform's output where the playbooks read it:

```bash
mkdir -p temp/deploy
terraform -chdir=x2sdk/conf/terraform output -json > temp/deploy/$cluster.tf.json
```

Terraform makes one subnet per network, one instance per host and worker, an
interface at each of the file's addresses, and a gp3 EBS volume per drive at its
full 1000 MB/s and 16000 IOPS.  Every address is private, and each machine's
ctrl interface also gets a public address, which AWS translates to the ctrl
address.  A replaced instance gets a new public address, and `terraform output`
gives it.  EC2 releases the public address when an instance stops, and an
instance with several interfaces may start again with none.  Replace such an
instance with `terraform apply -replace='aws_instance.machine["h1"]'` and the
other `-var` flags; its drives stay.

The range that `admin_cidr` gives reaches every port of every machine, and so
does the VPC.  You reach the machines at the public address: ssh on port 22,
and x2cli on the port of the node's x2-ctrl gateway.  The AWS samples set
`portbase: 21000`, so the port is 21001 on `aws-amd64-4`, and 21061 on the AWS
p samples, whose node serves ctrl from its fourth gateway.  The deploy prints
each node's x2cli line.

### Deploy the cluster
<a href="#deploy-the-cluster"></a>

```bash
(cd x2sdk/conf/deploy && ansible-playbook deploy.yml -e cluster=$cluster -e x2_image=$server -e x2ui_image=$ui)
```

The playbook does the following:

1. Locally, run `x2fs -create`, which allocates the topology from the cluster
   file and makes the instance directory `temp/deploy/aws-amd64-4p`.  The
   playbook prints the topology into it as `topo.ssim`, and leaves the tree's
   data as it was.
2. On each host, name each interface after its network, install the
   container runtime, and pull the image.  The first run boots the host again,
   so the names take effect.
3. Make an xfs filesystem on each drive, and mount it where the file says.
4. Size the huge-page pool with `x2tune` from the image, in a container that
   runs once.
5. Copy the instance directory to `/srv/x2/aws-amd64-4p`, and run the node:
   `x2sup -initdir:/instance` in a container named `x2-aws-amd64-4p`.
6. On each host under `ui`, copy the instance directory there too, and serve
   the console: `x2ui -initdir:/instance` from the `ui` image, in a container
   named `x2ui-aws-amd64-4p`.

The playbook tells you how to reach the cluster, in this order:

- For each node, the lines that reach it: an ssh tunnel to the node's gateway, then x2cli
  through it:
  `Connect with: ssh -f -N -L 127.0.0.1:<port>:<ctrl address>:<port> ubuntu@<address>; X2INITDIR=<instance> x2cli -gw:127.0.0.1:<port> -env:<cluster> -r`.
  x2cli sends a token in cleartext only to its own host, and the cluster serves no TLS,
  so ssh carries the connection, encrypted, to the node.  127.0.0.1 is not an address
  the instance lists, so `-env` names the cluster the instance's root token is for.
- For each UI host, once the page answers, the console's address and how to
  sign in: `Open the console at http://<address>:3000, and sign in on its
  connect dashboard with the ui token, which x2cfg -initdir:<instance> -token
  -user:ui prints`.  `terraform output console` prints the address again at
  any time.
- The command that prints the cluster's tokens:
  `Tokens: x2cfg -initdir:<instance> -token`.  The root token is the one
  `x2cli -r` signs in with, and the ui token a read-only one for the console.

The console port admits what every port of the cluster admits: the VPC and
`admin_cidr`.  The console relays a browser with no token to the gateways as
anon, so a console open to more addresses than the gateways would open the
gateways to them.  The UI host holds no token: x2ui reads the gateways from
the instance, and each browser signs in with a token of its own.  To serve
another port, give it to both tools, as `-var ui_port=<port>` and
`-e x2ui_port=<port>`.  The ui token reads every stream outside `/sys`, and
under `/sys` the cluster's tables on `/sys/cmd`, the alarms, the schemas and
the metrics; it reads no request, log, terminal or audit stream.  On a cluster
created from this release, ui writes only the rooms of the synth demo under
`/public/synth`, the views and chat of a VOD channel that `samp_vod -setup`
made, and the pairing and console sessions under `/tty`.  Any other write
needs a person to sign in.

A cluster created from an earlier release keeps its genesis rows, so there ui
writes everything that `all` may write.  Once that cluster runs this release,
give it the rows that genesis now creates, as root:

```bash
x2cli -r <<'EOF'
acl /public -addperm:ui:-wc
acl /topic -addperm:ui:-wc
acl /nats -addperm:ui:-wc
acl /cut -addperm:ui:-wc
acl /dev -addperm:ui:-w
path /public/synth -create -t:dir
acl /public/synth -addperm:ui:+rwc
EOF
```

The last two lines keep the synth demo's rooms open to the console.  Run
`samp_vod -setup` again on a cluster with a VOD channel, so the channel's
viewers seek and chat again.

Such a cluster also lacks the per-principal bit on `/tty`, so any user may
create another user's pairing page.  Set it as root:

```bash
echo 'acl /tty -update -perprincipal:Y' | x2cli -r
```

To deploy a cluster with no console, delete the UI host's line under `hosts:`
and the `ui:` line from the cluster file.  Terraform makes one machine for each
host, so it then makes no UI machine.  The playbook takes the UI hosts from the
`ui:` list, so it starts no x2ui and prints no console line.  A file that keeps
the host and drops only `ui:` still gets a machine, which runs nothing.

Run the playbook again to bring a host back to this state.  A running node
stays up.  To start the cluster again from its genesis, delete
`temp/deploy/aws-amd64-4p`, each host's `/srv/x2/aws-amd64-4p`, and the stores
on each host's data drives.  A new genesis refuses stores that an older one left.
The drives outlive their host's instance, so a host that Terraform replaced
keeps them too.

### Pick the container runtime
<a href="#pick-the-container-runtime"></a>

The cluster file's `runtime` picks how a host runs its node and its console,
and `kubelet` is the default.  Each runtime starts the containers when the host
boots, and again when one exits:

| runtime   | the host runs                   | a container is     | list them with |
| --------- | ------------------------------- | ------------------ | -------------- |
| `kubelet` | containerd, and a kubelet alone | a static pod       | `sudo crictl ps` |
| `docker`  | Ubuntu's docker.io              | a docker container | `sudo docker ps` |
| `podman`  | podman                          | a podman container | `sudo podman ps` |

- The kubelet reads its pods from `/etc/kubernetes/manifests`, and needs no API
  server and no CNI, since every pod uses the host's network.  Its API listens
  on loopback alone.  It pulls with the registry login in
  `/var/lib/kubelet/config.json`, since a static pod reads no pull secret.
- A pod maps the huge pages that it asks for, so the node's pod asks for the
  whole pool that `x2tune` sized.  `/etc/sysctl.d/60-x2-hugepages.conf` keeps
  that pool for the next boot, under every runtime.
- Under docker and the kubelet, the node's container runs without a seccomp
  profile, because the node makes user namespaces for its userprocs and their
  default profiles refuse that.  The console keeps the default profile.
- The bench workers run podman whatever the cluster's runtime: they are the
  benchmark's clients.

To deploy under another runtime once, give it to the playbook, as in
`-e runtime=docker`.  A host may state a `runtime` of its own, which it keeps.
A change of runtime leaves the old runtime's containers running, so remove
those first: the node's ports are taken while they run.

### Run a benchmark
<a href="#run-a-benchmark"></a>

```bash
(cd x2sdk/conf/deploy && ansible-playbook bench.yml -e cluster=$cluster -e bench=$bench -e x2_image=$server)
```

x2bench runs locally and starts each worker over ssh, at its public address.
It reaches the gateway at the first node's public address, with `-gw`.  The
playbook gets each worker machine ready for that:

1. Write the instance's `data/atfdb/benchhost.ssim`, one row per worker.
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

### Remove the machines
<a href="#remove-the-machines"></a>

Remove the workers alone with `terraform apply -var bench=""` and the other
variables as before.  Remove everything, and check that Terraform holds no
resource of the cluster afterwards:

```bash
terraform -chdir=x2sdk/conf/terraform destroy -var cluster=$cluster -var bench=$bench -var admin_cidr=0.0.0.0/32
test -z "$(terraform -chdir=x2sdk/conf/terraform state list)"
```

The destroy deletes the data drives too, and with them every stream the cluster
stored; copy out what you want to keep first.

Terraform keeps one state in `x2sdk/conf/terraform`, so it holds one cluster
at a time.  An apply of another cluster replaces the first one's machines.
Destroy a cluster before you apply the next, or give each cluster a workspace
of its own with `terraform -chdir=x2sdk/conf/terraform workspace new <cluster>`.

### All the steps in one script
<a href="#all-the-steps-in-one-script"></a>

`x2sdk/bin/x2sdk-deploy` runs every step of this guide on one host: it starts
the x2sdk image of a release, makes the machines, deploys the cluster from the
x2-server image of the same release, runs the benchtests of its bench file, and
removes the machines on every exit.  It runs the lines of this guide as they
stand: the comptest `x2sdk.DeployGuide` fails when a step's lines in the script
differ from the guide's.  It answers
Terraform's questions through the environment, with `TF_INPUT=0` and
`-auto-approve` in `TF_CLI_ARGS_apply` and `TF_CLI_ARGS_destroy`.

```bash
x2sdk/bin/x2sdk-deploy <version> aws-amd64-1p <env file>
```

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
2. For a private registry, log the host's `sudo docker` or `sudo podman` in to
   it.  `ghcr.io/algox2` is public and needs no login.  For ECR:

   ```bash
   aws ecr get-login-password --region <region> |
     sudo docker login --username AWS --password-stdin <registry>
   ```

   The cluster's hosts log in to an ECR registry themselves, with a token that
   the deploy makes from the key of step 3.
3. Put an AWS access key in the env file, readable only by you:

   ```
   AWS_ACCESS_KEY_ID=<key id>
   AWS_SECRET_ACCESS_KEY=<secret>
   AWS_DEFAULT_REGION=us-east-1
   ```

   The script passes the file to the container and deletes it.  The key needs:

   - every EC2 Describe action;
   - the creates of the cluster's resources: VPC, subnet, internet gateway, route
     table, security group, network interface, volume, placement group, capacity
     reservation, key pair and `RunInstances`, with `CreateTags` in them;
   - the changes and deletes of those resources.  Each resource the deploy makes
     has a `Name` tag that starts with the cluster's name, so a policy can limit
     these actions to `aws-*`;
   - for an ECR registry, `ecr:GetAuthorizationToken` and image pull from its
     `x2sdk`, `x2-server` and `x2-ui` repositories.

The script prints one `x2sdk-deploy.step` row per step and then
`x2sdk-deploy.summary`, which says `ok:Y` when every step passed.

### Example: the four AWS samples
<a href="#example-the-four-aws-samples"></a>

Each sample ran from the x2sdk container of an SDK release of 2026-10-28,
with the x2-server and x2-ui images of the same release, one cluster at a time
in us-east-1.  The container ran the image as published, with nothing copied
over it.  The public addresses below are replaced with documentation
addresses.

The capacity check of `aws-amd64-1p` and its bench file, before Terraform made
anything:

```
$ x2sdk/conf/terraform/capacity.sh aws-amd64-1p aws-amd64-1p-pub
us-east-1a  1 x c8a.4xlarge  can start
us-east-1a  1 x r8a.4xlarge  can start
us-east-1b  1 x c8a.4xlarge  can start
us-east-1b  1 x r8a.4xlarge  can start
us-east-1c  1 x c8a.4xlarge  refused: Insufficient capacity.
us-east-1c  1 x r8a.4xlarge  can start
...
us-east-1e  1 x c8a.4xlarge  refused: The requested configuration is currently not supported. ...
zones that can start every machine: us-east-1a us-east-1b us-east-1d us-east-1f
```

The last lines of `deploy.yml` for `aws-amd64-4`:

```
"msg": "Connect with: ssh -f -N -L 127.0.0.1:21001:10.20.1.11:21001 ubuntu@203.0.113.11; X2INITDIR=/x2sdk/temp/deploy/aws-amd64-4 x2cli -gw:127.0.0.1:21001 -env:aws-amd64-4 -r"
"msg": "Connect with: ssh -f -N -L 127.0.0.1:21001:10.20.1.12:21001 ubuntu@203.0.113.12; X2INITDIR=/x2sdk/temp/deploy/aws-amd64-4 x2cli -gw:127.0.0.1:21001 -env:aws-amd64-4 -r"
"msg": "Connect with: ssh -f -N -L 127.0.0.1:21001:10.20.1.13:21001 ubuntu@203.0.113.13; X2INITDIR=/x2sdk/temp/deploy/aws-amd64-4 x2cli -gw:127.0.0.1:21001 -env:aws-amd64-4 -r"
"msg": "Connect with: ssh -f -N -L 127.0.0.1:21001:10.20.1.14:21001 ubuntu@203.0.113.14; X2INITDIR=/x2sdk/temp/deploy/aws-amd64-4 x2cli -gw:127.0.0.1:21001 -env:aws-amd64-4 -r"
"msg": "Open the console at http://203.0.113.30:3000, and sign in on its connect dashboard with the ui token, which x2cfg -initdir:/x2sdk/temp/deploy/aws-amd64-4 -token -user:ui prints"
"msg": "Tokens: x2cfg -initdir:/x2sdk/temp/deploy/aws-amd64-4 -token"
```

What `bench.yml` measured, in MB/s: what the publishers wrote, or what the
readers read for the `sub` tests.  The bench files of the p samples run all of
`ci-%`, and that of `aws-amd64-4` the nine that CI runs on its AWS cluster of
the same shape, whose baselines make the last column.

| benchtest        | 1p   | 4p   | arm64-4p | 4    | CI |
| ---------------- | ---- | ---- | -------- | ---- | --- |
| ci-pingpong_128  | 557  | 361  | 564      | 299  | 342 |
| ci-pub_cmt_128   | 651  | 1069 | 1164     | 529  | 465 |
| ci-pub_cmt_3k    | 591  | 1347 | 1391     | 974  | 851 |
| ci-pub_gw_128    | 989  | 1875 | 1948     | 827  | 1646 |
| ci-pub_gw_3k     | 1791 | 3369 | 3513     | 1495 | 2983 |
| ci-pub_txn_128   | 663  | 1889 | 1705     | 823  | 1497 |
| ci-pub_txn_3k    | 1787 | 3507 | 3435     | 1495 | 2979 |
| ci-sub16x_cmt    | 1855 | 2460 | 2464     |      |  |
| ci-sub16x_txn    | 1858 | 2375 | 2428     |      |  |
| ci-sub1x_cmt     | 1241 | 2403 | 2413     | 1385 | 2041 |
| ci-sub1x_txn     | 620  | 2067 | 2311     | 714  | 766 |
| ci-zshm_ps4_1k   | 116  | 645  | 565      |      |  |
| ci-zshm_ps50_500 | 601  | 849  | 1064     |      |  |

The tests that move 3K messages stop at what a worker host's network carries:
about 1.5 GB/s on the one c7a.xlarge of `aws-amd64-4`, and 1.8 GB/s on the one
c8a.4xlarge of `aws-amd64-1p`.
