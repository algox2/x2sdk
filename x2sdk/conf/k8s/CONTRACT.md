# x2 on Kubernetes: the interface between the infra modules, kubex2 and the eks deploy guide

x2 on Kubernetes (EKS first), with x2 unchanged. Three parts share this contract:
the EKS root of OpenTofu `x2sdk/conf/tofu/eks` (with the shared `network` and `hosts`
modules, it makes the cluster and the x2 hosts), the controller kubex2 (`chart/kubex2/`,
txt/exe/kubex2/README.md) and the eks target's deploy guide (txt/x2sdk/guides/deploy-eks.md).
When a part needs to change the contract, change this file first.

Background: the reference deploy (x2sdk/conf/tofu + deploy), whose sibling directories
are `x2sdk/conf/tofu/`, `x2sdk/conf/cluster/*.yaml` and `x2sdk/conf/deploy/*.yml`; and its
kubelet runtime, `deploy/host-kubelet.yml` with `deploy/run-kubelet.yml`, which runs each
node as a static pod on the host network, the pod `kubex2 -staticpod:node` prints.

## The source of truth

The x2 cluster file, `x2sdk/conf/cluster/<cluster>.yaml` format: networks ctrl/int/ext with
a cidr each, hosts with an address on each network and drives, `nodes:` placing nodes on
hosts, optional `zone:` per node. OpenTofu reads it to make the hosts; `x2topo` reads it to
make the topology; kubex2 reads it from `spec.cluster` of an `X2Cluster`, runs x2topo on
it and makes the pods. Nothing derives addresses a second time.

## x2 hosts

One EC2 instance per x2 host, made by the shared `hosts` module (not a managed node group or an
ASG: a replaced instance must come back with the same addresses). Each instance:

- joins the EKS cluster as a self-managed node: by default on Canonical's Ubuntu 24.04
  EKS AMI (the reference deploy's OS and kernel), joined by its `bootstrap.sh`; or on the
  EKS-optimized AL2023 AMI, joined by nodeadm user data;
- has its **primary ENI** for Kubernetes only (the VPC CNI's node and pod IPs);
- has **three x2 ENIs**, made by OpenTofu as separate `aws_network_interface` resources
  at the cluster file's ctrl, ext and int addresses, attached at device index 1, 2, 3,
  tagged `node.k8s.amazonaws.com/no_manage=true` so the VPC CNI leaves them alone. The
  ENIs outlive the instance; a replaced instance gets the same three back;
- names and addresses none of them: kubex2's pods find each by its MAC, which the
  `network` module outputs (`hosts.<host>.enis.<net>.mac`). The user data only keeps the OS's own
  network setup off them (a systemd-networkd `Unmanaged=yes` file per MAC), since Ubuntu's
  cloud-init would run DHCP with policy routes on them;
- gets the kubelet labels `x2.algox2.com/cluster=<cluster>`, `x2.algox2.com/host=<host>`,
  `x2.algox2.com/netmode=host`, and the taint
  `x2.algox2.com/dedicated=<cluster>:NoSchedule`;
- runs one per-boot script, installed by its user data in cloud-init's per-boot directory
  and run once by the user data itself at first boot: it runs x2tune from the x2-server
  image under containerd, which sizes the huge-page pool from the node's rows (the root's
  `x2tune_ssim`, which user data writes as `/etc/x2.d/x2tune.ssim`) and on x86 writes
  `/etc/x2.d/tscfreq_khz`, as the x2tune of `x2sdk/conf/deploy/deploy.yml` does. Each start
  of a node pod writes the host's rows of the running release to that file (the `tune` init
  container), so a boot reads the root's rows only until the host's first node pod starts.
  There is no systemd unit and no sysctl.d file;
- has the security groups of the shared `network` module: int admits only the int group;
  ctrl and ext admit the VPC (the cluster's pods and nodes among it) and `admin_cidr`, and
  the ctrl ENI carries an EIP. The primary ENI keeps the EKS node security group.

kubex2 takes two inputs: the cluster file and `spec.network.enis`, the MAC of each host's
x2 ENIs, from the `network` module's output (the EKS root's `x2cluster_network`). An ENI
outlives its instance, so a replaced instance changes no value; an ENI made again has a
new MAC, which needs the `X2Cluster` updated.

## The node pod

As the reference deploy's static pod (`kubex2 -staticpod:node`): `hostNetwork: true`,
pinned to its host, the namespace labelled `pod-security.kubernetes.io/enforce=privileged`.
The `hostnet` init container (capability `NET_ADMIN`, an image with `ip`: busybox by
default, since the x2-server image has none) names the ENIs `ctrl`, `int`, `ext` on the
host, the names the reference deploy gives them and `x2db.nodeintf.intfname` holds, and
sets each one's MTU, address (static, no DHCP lifetime), table and rule, at every pod
start.

- kubex2 runs x2topo on the cluster file (step Plan) for the ports and sizes. Genesis
  (`x2fs -create`, the packed instance and the first tokens as Secrets) runs once inside
  the cluster, in kubex2's pod (step Genesis), from the x2-server image; it does nothing
  when the cluster's genesis Secret exists.
- Pod privileges: root, capabilities `NET_RAW NET_BIND_SERVICE IPC_LOCK NET_ADMIN`,
  seccomp `Unconfined`; not `privileged`, save the `tune` init container. Huge pages requested as `hugepages-2Mi`, exactly
  the pages the node maps; `/dev/shm` a memory emptyDir sized from the node's `shmmb`.
- The `tune` init container (`privileged`, the host's `/` mounted at `/host`) runs after the
  previous pod of the node is gone and before the node starts, at every pod start, a roll
  included (the StatefulSet's `updateStrategy` is `OnDelete`).  It writes the host's rows
  from the plan to `/etc/x2.d/x2tune.ssim` and runs `x2tune -tuneparam:hugepages` for the
  host's x2 nodes from `spec.image.server` under the host's containerd (`ctr run`, outside
  every pod's hugetlb limit), so x2tune lowers the pool to the nodes' pages while no process
  maps a huge page and otherwise grows it or refuses with `x2tune.mem_short`; a refusal fails
  the container, the kubelet runs it again with a growing delay, and the X2Cluster's
  conditions name its message.  `ctr` takes the image reference as written, so
  `spec.image.server` names its registry.  Then `x2tune -tuneparam:intmod` turns off adaptive
  rx moderation on the ENA interfaces at the node's addresses; a refusal there is logged and
  the node starts anyway.
- Storage: EBS CSI claims at each drive's `mount` (default), or hostPath, which whoever
  prepares the hosts mounts.
- Multi-AZ is a property of the cluster file (hosts in several AZs, `zone:` per node);
  single-AZ puts every host in one AZ. The VPC has one subnet per (x2 network, AZ); each
  x2 network's cidr in the cluster file is a supernet of its per-AZ subnets.

## Settled while building kubex2 and the modules

- **Instance size:** an x2 host is the cluster file's `hostsize`, and `memgb` states its RAM
  in GiB.  x2topo fits the nodes of each host within it (their `memmb` and `shmmb` plus
  1024 MB) or refuses the file (`x2topo.hostmem`, `x2topo.hostram` when no `memgb` is
  stated), so step Plan stops with `PlanRefused`; the hosts module stops a plan whose
  `memgb` exceeds the type's RAM.
- **ENI indexes:** a host on fewer networks (the console: ctrl and ext) takes contiguous
  device indexes, so ext may be index 2. Nothing goes by index: kubex2 finds ENIs by MAC.
- **maxPods:** sized from the primary ENI only; the x2 ENIs take the other slots.
- **Replies leave by the ENI they came in on:** a routing table and rule per x2 ENI, set by
  the `hostnet` init container. Without it a reply to the
  kubelet's probe on ctrl leaves by eth0 and the source/dest check drops it.
- **Multi-AZ routes:** the `hostnet` init container routes each x2 network's cidr through its subnet's gateway
  (subnet base + 1), from `spec.network.subnets` (one entry per zone); the host is
  placed in the AZ whose subnets hold its addresses. kubex2 refuses a node whose zone
  is missing from the map; the tofu plan fails on a `zone:` that disagrees with the AZ.
- **ctrl Service:** a selectorless EndpointSlice of the cluster file's ctrl addresses.
- **Pod Security:** the node pod needs a `privileged` namespace as specified (NET_RAW,
  NET_ADMIN, IPC_LOCK, seccomp Unconfined, the `tune` init container's privilege and the
  hostPath of the host's `/`).

## Settled on EKS

- **Boot order:** the kubelet reads the huge-page pool only when it starts. At first boot
  the user data runs the per-boot script before the join, on both AMIs. At later boots
  AL2023's `nodeadm-run` starts the kubelet after cloud-init's final stage, so the script
  runs first; on Ubuntu the kubelet snap starts on its own, so the script, when it had to
  change the pool, restarts a kubelet that is already up (`systemctl try-restart`). The
  `tune` init container restarts no kubelet, since a restart admits every pod again: the
  kubelet admits a node pod against the pool it read at its start, before the init
  container runs, so a pool that the container lowers still admits the pod, and a pod that
  asks more pages than that pool held is rejected (`OutOfhugepages-2Mi`) until the pool is
  raised and the kubelet restarted on the host. The
  TSC file needs no order: x2 reads it when each process starts, and a file left by the
  previous boot states the same rate.
- **VPC CNI:** it must keep to the primary ENI (`MAX_ENI=1`, `WARM_ENI_TARGET=0`) from
  before any node joins, or it may attach its own ENI at device index 1. The examples add
  prefix delegation so the one ENI holds the system nodes' pods.
- **Console host:** the console runs on the system node group, so a cluster file for
  Kubernetes needs no `ui:` host (one would be made as an idle x2 host).
- **Storage:** the instance claim takes its own baseline gp3 class (`<className>-instance`):
  EBS caps IOPS at 500 per GiB, so a 1 GiB volume cannot take the drives' 1000 MiB/s.
- **Huge pages:** a host's huge-page pool is at least the sum, over its x2 nodes, of
  ceil(hugemb × 10^6 / 2097152) pages of 2 MiB, which x2tune reserves at each boot and each
  start of a node pod, and each
  node pod asks for exactly its own count as `hugepages-2Mi` (count × 2Mi): hugemb 11386
  gives 5430 pages.  A node whose count is 0 (a `perf:N` node of the samples: its heap maps
  ordinary pages) asks none and mounts no huge-page volume.
- **Genesis:** runs x2topo and x2fs from the x2-server image (`spec.image.server`), so the
  instance is made by the binaries the nodes run.
