# eks

The OpenTofu root that makes an X2 cluster's machines on Amazon EKS from the cluster file
`x2sdk/conf/cluster/<cluster>.yaml`, the file the reference root `x2sdk/conf/tofu` reads.
Both roots call the shared modules `../modules/network` and `../modules/hosts`, so a host
gets the same addresses, ENIs and public address in either.  kubex2 then runs the nodes
on the hosts.

## What it makes

| Part         | Made by                     | What                                                |
| ------------ | --------------------------- | --------------------------------------------------- |
| network      | `../modules/network`        | VPC, the file's subnets, security groups, ENIs      |
| node subnets | `main.tf`                   | per node AZ: a private /20 behind NAT, a public /24 |
| EKS cluster  | community EKS module        | control plane, add-ons, system nodes, access entry  |
| IAM          | `iam.tf`                    | the nodes' role, the EBS CSI role                   |
| hosts        | `../modules/hosts`, `join/` | one self-managed node per host, ctrl EIP            |
| workers      | `../modules/hosts`          | the bench file's workers and extra hosts, ctrl EIP  |

- node subnets: EKS needs two AZs, so the node AZs are the hosts' AZs, then the region's.
  The node subnets start at the VPC's fifth /20 and the public ones at its seventeenth
  /24; the plan stops when one overlaps a network of the file.
- EKS cluster: the VPC CNI keeps to each node's primary ENI (`MAX_ENI=1`), so it takes
  no device index of an x2 ENI, and leaves the x2 ENIs alone (`no_manage`).
- hosts: each instance's primary interface sits on its AZ's node subnet with the EKS
  node security group; the host's ctrl, int and ext addresses sit on ENIs, and the ctrl
  ENI carries the EIP that admin_cidr reaches the host at.  The hosts carry no data
  volume: kubex2's StorageClass claims EBS CSI volumes.  IMDS hop limit 1 keeps the
  instance role's credentials from pods on the pod network.  The node pod runs on the
  host network, and its hostnet init container names and addresses the x2 ENIs.
- workers: with `bench`, the bench file `x2sdk/conf/bench/<bench>.yaml` adds its workers
  and extra hosts, as in the reference root: ENIs at the bench file's addresses, at its
  hostsize, with the hosts' AMI, key and placement group.  They join nothing and get
  no instance profile and no node tags; bench.yml prepares them over ssh as on the ssh
  target, and `bench=""` destroys them alone.  A bench needs `os` ubuntu and a
  `public_key`, since bench.yml installs with apt and logs in as ubuntu to the workers
  and, for its gateway tunnel, to node 0's host.

## Join

`join/` renders each node's cloud-init user data and calls no AWS API.  At first boot
the script writes the host's rows of `x2tune_ssim` to `/etc/x2.d/x2tune.ssim`, then
installs and runs the per-boot script (`files/x2-host-boot.sh.tftpl`), which cloud-init
runs at every later boot.  The per-boot script pulls `image` into containerd when it is
absent (an ECR image with the token of the AMI's credential provider) and runs its
x2tune, which sizes the huge-page pool for the host's x2 node, as deploy.yml's x2tune
does on the reference deploy, and states the TSC rate in `/etc/x2.d/tscfreq_khz`; a
kubelet already up restarts when the pool changed.  It leaves the x2 ENIs to the x2 pod: networkd ignores each by MAC, and
their addresses, routes and rules from the first boot go.  An ENI that attached after
networkd ran has no routes, so each `ip route flush ... || true` accepts an empty table.
Then `/etc/eks/bootstrap.sh` joins the node (os ubuntu, the default), or a nodeadm
NodeConfig part does (al2023), with the labels `x2.algox2.com/cluster`, `/host` and
`/netmode=host`, which the node pod's affinity names, and the taint
`x2.algox2.com/dedicated=<cluster>:NoSchedule`.  User data runs at first boot only, so a change to it
replaces the instance; its ENIs and EIP outlive it.

The host names no interface: kubex2 finds each x2 ENI by its MAC (`x2cluster_network`).

## Variables

| Variable     | Meaning                                                         |
| ------------ | --------------------------------------------------------------- |
| cluster      | the cluster file's name                                         |
| bench        | the bench file whose workers to make; empty for none            |
| region, azs  | the region; the AZs of a file whose nodes name no zone          |
| admin_cidr   | ranges that reach every port of the hosts and the EKS API       |
| os           | ubuntu (default) or al2023                                      |
| public_key   | the ssh key the hosts and workers admit; empty for none         |
| x2tune_ssim  | x2tune's rows of the topology, as deploy.yml writes them        |
| image        | the x2-server image, whose x2tune each host runs at every boot  |

`variables.tf` lists the rest: the Kubernetes version, the system node group, the
placement group.

## Outputs

`x2cluster_network` is kubex2's `spec.network` for the X2Cluster: mode host, the MTU, each
zone's subnets, and each host's ENIs by MAC.  `machines` gives each host its public
address and MACs, workers included, as the reference root's output does, and its instance
id, which eks-cluster.yml names for a host that did not join; `kubeconfig_command` and
`eks_cluster_name` give the rest.

## Use

```sh
bin/x2topo -cfg:aws-amd64-3az -invdir:"" -printssim > temp/aws-amd64-3az.topo.ssim
{ grep -E '^x2db\.x2node ' temp/aws-amd64-3az.topo.ssim
  grep -E '^x2db\.(nodeintf|core) ' temp/aws-amd64-3az.topo.ssim; } > temp/aws-amd64-3az.x2tune.ssim
tofu -chdir=x2sdk/conf/tofu/eks init
tofu -chdir=x2sdk/conf/tofu/eks apply -var cluster=aws-amd64-3az -var region=us-east-2 \
    -var admin_cidr=203.0.113.7/32 -var image=<registry>/x2-server:<tag> \
    -var x2tune_ssim="$(cat temp/aws-amd64-3az.x2tune.ssim)"
$(tofu -chdir=x2sdk/conf/tofu/eks output -raw kubeconfig_command)
tofu -chdir=x2sdk/conf/tofu/eks output -raw x2cluster_network
```

The two greps write x2tune's rows as `x2sdk/conf/deploy/deploy.yml` writes them, each
x2node before the rows that name it.  The root keeps its state locally, as the reference
root does.

## Checks

`tofu init -backend=false && tofu validate` checks the root.  `tofu test` here
(`tests/eks.tftest.hcl`) plans the network and the checks of aws-amd64-4p with its bench
workers on mock providers; the community EKS module plans on no mock, so its runs target
the network.  `tofu test` in `join/`, `../modules/network` and `../modules/hosts` checks
the join, the placement and the ENIs, and the hosts as this root makes them, the ctrl
EIP and an extra host included.
