## Deploying a cluster on Amazon EKS
<a href="#deploying-a-cluster-on-amazon-eks"></a>

The eks target, `X2SDK_TARGET=eks` of `x2sdk-deploy`, runs the same cluster file
on Amazon EKS.  OpenTofu's EKS root, `x2sdk/conf/tofu/eks`, makes the machines at
the file's addresses with the modules of the reference root, plus an EKS cluster
that the hosts join as nodes (the README in `x2sdk/conf/tofu/eks`).  The
controller kubex2 then makes the genesis and runs each node as a pod on its
host, from one X2Cluster object that holds the cluster file, with no copy of the
file and no key of its own.  The node's pod is the one the kubelet runtime of the
ssh target runs as a static pod, made by the same function of kubex2.  The
README of kubex2 is the reference for each step and field below.  The EKS root makes
the bench file's workers as the reference root does, plain machines beside the
EKS cluster that join nothing.

Start with the steps of [Deploying a cluster on AWS](/txt/x2sdk/guides/deploy.md),
the start of both targets, through
[Make the ssh key and check the capacity](/txt/x2sdk/guides/deploy.md#make-the-ssh-key-and-check-the-capacity).
The steps below run in the x2sdk container, read its four variables, and run
kubectl and helm 3.8 or later besides OpenTofu and Ansible.

### Make the machines and the EKS cluster
<a href="#make-the-machines-and-the-eks-cluster"></a>

Write the rows that each host's x2tune reads, from x2topo, and make the network,
the EKS cluster, the hosts and the workers in the zone of `/tmp/az`.
The hosts and the workers admit your ssh key, which the benchmark logs in with.
`admin_cidr` is the range that reaches the machines, here the address of this
host.  The apply's wall time is in
[Choosing a target](/txt/x2sdk/guides/deploy.md#choosing-a-target):

```bash
bin/x2topo -cfg:$cluster -invdir:"" -printssim > /tmp/topo.ssim
{ grep -E '^x2db\.x2node ' /tmp/topo.ssim
  grep -E '^x2db\.(nodeintf|core) ' /tmp/topo.ssim; } > /tmp/x2tune.ssim
tofu -chdir=x2sdk/conf/tofu/eks init
tofu -chdir=x2sdk/conf/tofu/eks apply -var cluster=$cluster -var bench=$bench -var azs="[\"$(cat /tmp/az)\"]" -var image=$server \
    -var x2tune_ssim="$(cat /tmp/x2tune.ssim)" -var public_key=~/.ssh/id_ed25519.pub \
    -var admin_cidr=$(curl -sf https://checkip.amazonaws.com)/32
```

### Install kubex2
<a href="#install-kubex2"></a>

Point kubectl at the EKS cluster, apply the X2Cluster CRD, and install kubex2 from
the x2-server image, which carries kubex2:

```bash
$(tofu -chdir=x2sdk/conf/tofu/eks output -raw kubeconfig_command)
kubectl apply --server-side --force-conflicts -f x2sdk/conf/k8s/chart/kubex2/crds/
helm upgrade --install kubex2 x2sdk/conf/k8s/chart/kubex2 --namespace kubex2 --create-namespace --wait \
    --set image.repository=${server%:*} --set image.tag=${server##*:}
```

Helm installs a chart's `crds/` only when it first installs the chart, and leaves
the CRD as it was on every upgrade, so kubectl applies it on every install and
upgrade: a release whose X2Cluster has a new field needs the new CRD, since the
API server drops a field the CRD lacks.

WARNING: whoever may write an X2Cluster may have kubex2 run any workload, privileged
pods included, in the namespaces kubex2 watches.  Grant write access to `x2clusters`
only to those who may create privileged pods there.

### Deploy the cluster
<a href="#deploy-the-cluster"></a>

Write OpenTofu's output, and run `eks-cluster.yml`.  With `tls` in the cluster
file the playbook first serves TLS ([Serve TLS and make the users](#serve-tls-and-make-the-users)).
Then it writes the X2Cluster to `temp/deploy/<cluster>.x2cluster.json`:
`spec.cluster` holds the file's text, `spec.network` the MAC of each host's x2
interfaces, by which the node pods find them, and `spec.node.tlsconf` the
`x2db.tlsconf` row of the nodes' TLS files.  It applies the X2Cluster and waits
until kubex2 reports every node up.  On a first deploy that wait ends when the
cluster is `Ready`; on a change that rolls the nodes it can pass on the old pods
before the roll starts:

```bash
mkdir -p temp/deploy/$cluster
tofu -chdir=x2sdk/conf/tofu/eks output -json > temp/deploy/$cluster.tf.json
(cd x2sdk/conf/deploy && ansible-playbook eks-cluster.yml -e cluster=$cluster -e x2_image=$server -e x2ui_image=$ui)
```

A host whose first boot fails never joins EKS, and its node pod would stay
Pending ("didn't match Pod's node affinity/selector"): the playbook waits up to
10 minutes for each host to be a Ready node, then stops as
`eks-cluster.join_timeout` with each missing host's instance id, and
`aws ec2 get-console-output --instance-id <id> --latest --output text` prints
that host's boot log.

`kubectl -n x2 get x2cluster` shows the phase, and the status holds a condition
per step of kubex2.  When a change of the X2Cluster changes the node pod, as a
new `spec.image.server` does, kubex2 rolls the nodes: it restarts one pod at a
time, each after every node is up and every gateway answers
([The roll and the gateway check](#the-roll-and-the-gateway-check)), and the
condition `Rolled` reads True when the last pod runs the new template.  The roll
of four pods of `aws-amd64-4` takes about a minute.

### Copy the instance
<a href="#copy-the-instance"></a>

kubex2 made the cluster's genesis in its pod, and keeps the instance, with its
tokens, in the Secret `<cluster>-genesis`.  Copy the instance into
`temp/deploy/<cluster>`, where `deploy.yml` leaves it on the ssh target; the
playbook also writes the cluster's `known_hosts`, from the host key of each
machine, and the rows x2tune reads:

```bash
(cd x2sdk/conf/deploy && ansible-playbook eks-instance.yml -e cluster=$cluster -e bench=$bench)
```

The tunnel line of
[Reach the cluster from outside its VPC](/txt/x2sdk/guides/deploy.md#reach-the-cluster-from-outside-its-vpc)
then reaches a node with x2cli.  Run the playbook again after a `tofu apply`
that replaced an instance: until then ssh to it fails with `Host key
verification failed`.

### Serve TLS and make the users
<a href="#serve-tls-and-make-the-users"></a>

With `tls` in the cluster file, `eks-cluster.yml` runs `tls.yml`, as `deploy.yml`
does on the ssh target, and stores host `<h>`'s key, certificate and `ca.crt` in
the Secret `<cluster>-tls-<h>` of the namespace `x2`, which kubex2's node pod
mounts read-only at `/instance/tls`.  Each deploy run issues a certificate again
within 30 days of its expiry and writes the Secret again; a node serves the new
certificate from its next restart.  With `users`, kubex2's step Users
makes each user once every node is up, and keeps its token in the Secret
`<cluster>-user-<user>`.  kubex2 sends root's token to the nodes over TLS: it
trusts the cluster by the `ca.crt` of a node's Secret and dials the TLS ctrl port.  With `userprocs`, `eks-cluster.yml` makes each
userproc in node 0's pod, after the users.
[Serve TLS and make the users](/txt/x2sdk/guides/deploy.md#serve-tls-and-make-the-users)
says where the CA and the keys live and how a client logs in.

The Kafka check of the ssh target does not run on this target, since it logs in
with a token that `users.yml` writes on the machine that runs the deploy.

### Run a benchmark
<a href="#run-a-benchmark"></a>

[Run a benchmark](/txt/x2sdk/guides/deploy.md#run-a-benchmark) runs with the same
line as on the ssh target: x2bench reaches the first node's gateway through an
ssh tunnel to its host, and starts its TCP workers on the bench file's workers.
A shm worker is an unconfined userproc that x2sup starts in its node's pod, as
on the ssh target.  The nine benchtests of `aws-amd64-4-pub` take about 4
minutes; [Choosing a target](/txt/x2sdk/guides/deploy.md#choosing-a-target)
holds their figures beside the ssh target's.

### Remove the cluster
<a href="#remove-the-cluster"></a>

The drives are EBS volumes that kubex2 claims, and their StorageClass keeps a
volume after its claim goes.  Delete the namespace, which stops the node pods,
destroy the machines and the EKS cluster, and delete the volumes the claims
held:

```bash
vols=
if [ -n "$(tofu -chdir=x2sdk/conf/tofu/eks state list module.eks.aws_eks_cluster.this 2>/dev/null)" ] && $(tofu -chdir=x2sdk/conf/tofu/eks output -raw kubeconfig_command); then
    vols=$(kubectl get pv -o jsonpath="{.items[?(@.spec.claimRef.namespace=='x2')].spec.csi.volumeHandle}")
    kubectl delete namespace x2 --ignore-not-found --timeout=15m || true
fi
tofu -chdir=x2sdk/conf/tofu/eks destroy -var cluster=$cluster -var image=$server -var x2tune_ssim= -var admin_cidr=0.0.0.0/32
test -z "$(tofu -chdir=x2sdk/conf/tofu/eks state list)"
for vol in $vols; do aws ec2 wait volume-available --volume-ids $vol; aws ec2 delete-volume --volume-id $vol; done
```

The namespace and the volumes are read only while the state holds the EKS
cluster, and the volumes go once no instance holds them.  The removal of
`aws-amd64-4` takes about 17 minutes, most of it the destroy of the EKS
cluster.  The removal deletes the drives, and with them
every stream the cluster stored; copy out what you want to keep first.

### The machines and the objects
<a href="#the-machines-and-the-objects"></a>

| part        | made by                                                       | what |
| ----------- | ------------------------------------------------------------- | ---- |
| machines    | OpenTofu root `x2sdk/conf/tofu/eks`                           | the modules `network` and `hosts` of the reference root, an EKS cluster |
| host tuning | x2tune, at every boot of a host and every start of a node pod | the huge-page pool for the host's node, the TSC rate |
| controller  | chart `x2sdk/conf/k8s/chart/kubex2`                           | kubex2, its CRD `X2Cluster`, the StorageClasses |
| genesis     | kubex2, step Genesis                                          | `x2fs -create` in kubex2's pod, kept in Secrets |
| nodes       | kubex2, step Apply                                            | a StatefulSet per node, the ctrl and ext Services, the console |

- machines: each host is one EC2 instance, joined to EKS as a self-managed node,
  with the file's ctrl, int and ext addresses on ENIs and a public address on
  ctrl that `admin_cidr` reaches (the README in `x2sdk/conf/tofu/eks`).
  A replaced instance comes back with the same ENIs, so its node keeps its
  addresses.
- host tuning and nodes: x2tune reserves for each node ceil(hugemb × 10^6 / 2097152)
  pages of 2 MiB, and the node's pod asks for exactly those pages as `hugepages-2Mi`;
  a node that maps no huge page, such as each node of `aws-amd64-4`, asks none.
  x2tune runs at each boot of a host, before the kubelet, from the rows in
  `/etc/x2.d/x2tune.ssim`, and again in the `tune` init container of each node
  pod, after the old pod has stopped and before the node starts
  ([The roll and the gateway check](#the-roll-and-the-gateway-check)).
  kubex2's step Plan runs x2topo on the cluster file, which fits each host's nodes
  within the file's `memgb` or refuses it, and the X2Cluster's condition then reads
  `PlanRefused` with x2topo's message.
- nodes: every object of a cluster belongs to its `X2Cluster`, so deleting the
  `X2Cluster` deletes them; the genesis and token Secrets stay, so the next
  `X2Cluster` of the same name finds the same cluster.

### Host networking
<a href="#host-networking"></a>

A node pod runs on its host's network (`hostNetwork: true`), as a node of the ssh
target does.  Its `hostnet` init container finds each of the host's three x2 ENIs
by the MAC that `spec.network.enis` gives, names it `ctrl`, `int` or `ext`, and
sets its address, MTU and a routing table of its own, at every start of the pod.
The pod's affinity names the labels the EKS root gives the host's Kubernetes node,
`x2.algox2.com/cluster`, `x2.algox2.com/host` and `x2.algox2.com/netmode=host`,
and a taint keeps every other pod off the host.  NetworkPolicy does not apply to a
pod on the host's network, so the security groups of the `network` module fence
the nodes, as on the ssh target.

### Credentials and IAM
<a href="#credentials-and-iam"></a>

- The deploy's AWS credentials also make the EKS cluster and its IAM roles
  ([All the steps in one script](/txt/x2sdk/guides/deploy.md#all-the-steps-in-one-script)
  lists the permissions).
- The EKS root makes the hosts' role (the join, image pulls, the VPC CNI and SSM's
  shell) and, through EKS Pod Identity, the EBS CSI driver's role.  An IMDS hop
  limit of 1 keeps the hosts' role from pods on the pod network.
- Step Genesis keeps the instance directory in the Secret `<name>-genesis` and
  each first token in `<name>-token-<user>` (root, ui, bench); step Users mints a
  token per user of `spec.users` into `<name>-user-<user>`.  Whoever reads
  `<name>-genesis` or `<name>-token-root` is x2's root.

### The X2Cluster
<a href="#the-x2cluster"></a>

The deploy writes one `X2Cluster` (group `x2.algox2.com`, version `v1alpha1`) per
cluster, and kubex2 writes what it sees to its status: a phase and a condition
per step.

| field       | what it holds |
| ----------- | ------------- |
| `cluster`   | the cluster file's text |
| `image`     | the x2-server and x2-ui images; a change rolls the node pods |
| `network`   | mode `host`, the MTU, each zone's subnets, each host's ENIs by MAC |
| `storage`   | csi claims of a StorageClass per drive, or hostPath |
| `node`      | the node pod's `/dev/shm`, env, seccomp profile, TLS row and apps |
| `console`   | whether the console runs, and its port |
| `users`     | the users to make, each with a token Secret |
| `overrides` | partial objects merged into the objects kubex2 applies |
| `replace`   | a token per node to bring back with empty drives |

- `image`: a new image rolls the node pods one at a time, as a new `x2_image`
  rolls the ssh target's hosts.  A build whose message layout differs from the
  genesis's stops on the first node it reaches, with `message layout conflict`,
  and the roll holds there.
- `overrides`: overrides have run only in comptest `kubex2.Override`, never on
  EKS.
- `replace`: kubex2 starts a replace only on three nodes or more, each other node
  up.  A replace has run only in comptest `kubex2.Replace`, never on EKS.

### The roll and the gateway check
<a href="#the-roll-and-the-gateway-check"></a>

A node pod's readiness probe connects to the ctrl port, and passes while an x2
gateway answers no command, so only a command shows the cluster well.  Every
`-resync` seconds kubex2 runs `x2diag gateway` and reads its verdict of each
gateway: `answers`, `silent` (its node up in x2) or `down`
(the section The gateway diagnostic of the README of x2diag).
The cluster is `Ready` when every node pod is ready, x2 records every node up and
every gateway answers; a silent gateway sets condition `Gateways` False with
reason `Silent`, and the phase `Degraded`.

A change of the pod template rolls the nodes one at a time: kubex2 deletes the
next node's pod only once every node is well.  A stale node that is the only one
unwell restarts first, since a restart is what fixes it; any other unwell node
holds the roll.  kubex2 restarts nothing else for a silent gateway.  Comptest
`kubex2.Health` replays the gateway events that hold a roll and restart a stale
node.  The ssh
target's `deploy.yml` restarts its running nodes one host at a time on the same
`x2diag` verdict.

Each start of a node pod sizes its host's huge-page pool.  The StatefulSet makes
the new pod only once the old one is gone, so the pod's `tune` init container
runs after the old node stops and before the new one starts.  It writes the rows
of the host's nodes from kubex2's plan as the host's `/etc/x2.d/x2tune.ssim`,
which the host's boot also reads, and runs x2tune from `spec.image.server` under
the host's containerd, outside the pod's limits: x2tune sets the pool to exactly
the nodes' pages while no process maps one, so a roll onto a release whose nodes
map fewer pages frees the rest.  When a process still maps huge pages and the
pool it keeps leaves the nodes too little RAM, x2tune refuses with
`x2tune.mem_short`, the pod stays in its init containers, and the roll waits on
that node: the condition `Rolled` names x2tune's message.  Stop that process,
then delete the node's pod.  The kubelet admits a node pod against the pool it
read when it started, before any init container runs, and sizing the pool
restarts no kubelet; a pod that asks for more pages than that is rejected
(`OutOfhugepages-2Mi`, which `Rolled` names)
([Limits](#limits)).

### The console
<a href="#the-console"></a>

kubex2 runs the console as a Deployment on the system nodes, behind the Service
`<cluster>-console` of the namespace `x2`, port `http` (`spec.console.port`,
3000).  kubex2 makes no Ingress, and the EKS root installs no ingress
controller.  Forward the Service's port to reach the console:

```bash
kubectl -n x2 port-forward service/$cluster-console 3000
```

kubex2's NetworkPolicy `<cluster>-console` admits only the pods of the namespace
`x2` to the console, and the EKS root's VPC CNI enforces no policy.  The console
relays a browser to the gateways, and the gateways take a browser that has not
signed in as `anon`: an Ingress that you put before the console opens anon's view
to every client that reaches it, so keep it internal or behind an allow list.

[Reach the cluster from outside its VPC](/txt/x2sdk/guides/deploy.md#reach-the-cluster-from-outside-its-vpc)
covers x2cli and the clients of the gateways.

### Limits
<a href="#limits"></a>

- A Kafka client reaches each node at its own ext address, which a Metadata
  answer names, so it needs a route to every node; a load balancer serves only
  as the first address a client asks.
- `kubectl port-forward` reaches no gateway, since a gateway binds only its
  node's addresses: forward the console's port, or `kubectl exec` x2cli in a
  node pod.
- Without `tls` in the cluster file the cluster serves no TLS, and kubex2 runs
  `x2diag` and `x2cli` from its pod as root, so root's token crosses the VPC to a
  ctrl address in cleartext.  With `tls` they dial the TLS ctrl port and trust the
  cluster's `ca.crt`
  ([Serve TLS and make the users](#serve-tls-and-make-the-users)).
- A `byoj` userproc does not run: it starts a podman or docker container on
  the host, and the node's pod holds neither.  A confined userproc needs x2sup's
  jail ([Put programs on the nodes and declare userprocs](/txt/x2sdk/guides/cluster.md#put-programs-on-the-nodes-and-declare-userprocs)).
- A Kubernetes service account token logs in as no user, since its `sub` claim
  holds `:`; give the app a token Secret.
- kubex2 makes no metrics object: point a scraper at the nodes' ctrl addresses.
- After every node pod restarts at once, the leaders of the `/sys/txn`
  partitions can gather on one or two nodes; send them home from `x2cli` with
  `part /sys/txn/part-% -update -prefer:home -force`.
- `hostPath` storage needs the drives mounted at the file's paths by whoever
  prepares the hosts: the `hosts` module makes no volume for it.
- A change that raises a node's huge pages past the pool its host's kubelet
  started with leaves the node's new pod rejected (`OutOfhugepages-2Mi`): the
  kubelet reads the pool only when it starts.  On that host, as root, raise the
  pool to the pages `Rolled` names and restart the kubelet:
  `sysctl -w vm.nr_hugepages=<pages> && systemctl restart kubelet`
  (`snap.kubelet-eks.daemon` on Ubuntu).  A change that lowers them needs
  nothing.
- The `tune` init container runs privileged with the host's `/` mounted, and
  calls the host's `ctr` with the image of `spec.image.server`, which must name
  its registry, as an ECR image does.
