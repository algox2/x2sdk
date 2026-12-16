## kubex2 - Kubernetes controller for x2: runs X2Cluster objects


### Syntax
<a href="#syntax"></a>
```usage
kubex2: Kubernetes controller for x2: runs X2Cluster objects
Usage: kubex2 [options]
    OPTION      TYPE    DFLT                                                    COMMENT
    -in         string  ""                                                      Input directory or filename; empty loads nothing
    -crd                                                                        Print the X2Cluster CRD from the kubex2 ctypes of -in, and exit
    -render                                                                     Plan the X2Cluster of -cr and print the objects kubex2 would apply, then exit
    -cr         string  ""                                                      (with -render) an X2Cluster as JSON
    -apiserver  string  ""                                                      Kubernetes API URL; empty: the in-cluster service
    -tokenfile  string  "/var/run/secrets/kubernetes.io/serviceaccount/token"   Bearer token file; empty sends none (kubectl proxy)
    -cafile     string  "/var/run/secrets/kubernetes.io/serviceaccount/ca.crt"  CA of the API server
    -ns         string  ""                                                      Reconcile the X2Clusters of this namespace; empty: every namespace
    -resync     double  5                                                       Seconds between passes over the clusters
    -once                                                                       One pass, then exit
    -workdir    string  "temp/kubex2"                                           Directory for x2topo's rows and the genesis; tokens pass through here
    -world      string  ""                                                      (with -health, -render) Wnode, x2diag gateway, x2db.oidc, x2rest.User rows
    -health                                                                     Print what Gateways, Replace, Roll, Oidc, Ready decide for -cr in -world; exit
    -staticpod  string  ""                                                      Print static pod node, tune or console of -host of cluster file -cfg; exit
    -cfg        string  ""                                                      The cluster file; with -render or -health, it replaces spec.cluster of -cr
    -host       string  ""                                                      (with -staticpod) the host of the cluster file the pod runs on
    -image      string  ""                                                      (with -staticpod) the pod's image
    -tlsconf    string  ""                                                      (with -staticpod:node) x2db.tlsconf row of /instance/tls; empty: none
    -app...     string                                                          (with -staticpod:node) An app of spec.node.apps, <name>=<image>; repeat for each
    -port       int     3000                                                    (with -staticpod:console) the console's port
    -poolkb     int     0                                                       (with -staticpod:node) the host's huge-page pool in kB; 0 skips the check
    -verbose    flag                                                            Verbosity level (0..255); alias -v; cumulative
    -debug      flag                                                            Debug level (0..255); alias -d; cumulative
    -trace      string  ""                                                      Trace expression: log categories to enable, as category[:filter],...
    -help                                                                       Print help and exit; alias -h
    -version                                                                    Print version and exit
    -signature                                                                  Show signatures and exit; alias -sig
```

### Description
<a href="#description"></a>
kubex2 runs x2 clusters on Kubernetes.  An `X2Cluster` object (group `x2.algox2.com`,
version `v1alpha1`) holds the cluster file in `spec.cluster` and the images, network,
storage and users around it; kubex2 creates the cluster's objects and writes what it sees
to the object's status.  kubex2 is the one install of the nodes on Kubernetes.  Per
X2Cluster it makes, owned by the X2Cluster, a StatefulSet per node; the ctrl and ext Services with their EndpointSlices; the
PodDisruptionBudget; and the console.  Steps `Genesis`, `Oidc` and `Users` make the
genesis and token Secrets, the issuers and the users.  The kubex2 chart
(x2sdk/conf/k8s/chart/kubex2) makes the cluster-wide StorageClasses `x2-gp3` and
`x2-gp3-instance` that `spec.storage` names by default.

Each node pod asks for the huge pages its node maps, ceil(hugemb × 10^6 / 2097152) pages
of 2 MiB, as `hugepages-2Mi`: the count x2tune reserves for the node in its host's pool
(hugemb 11386 gives 5430 pages, `10860Mi`).  A node of count 0, such as a `perf:N` node
whose heap maps ordinary pages, asks none and gets no huge-page volume.  x2topo plans
`spec.cluster` within each host's `memgb`, the RAM the cluster file states, and refuses a
file whose nodes do not fit (step `Plan` stops with `PlanRefused`).

The node pod's init container `tune` sizes the host's huge-page pool before the node
starts, at every start of the pod, a roll's included.  Privileged, with the host's `/` at
`/host`, it writes the rows of the host's x2 nodes from the plan to the host's
`/etc/x2.d/x2tune.ssim` and runs `x2tune -tuneparam:hugepages` from `spec.image.server`
under the host's containerd (`ctr run`), outside the pod's hugetlb limit: x2tune lowers the
pool to the nodes' pages when no process on the host maps a huge page, and otherwise grows
it, or refuses with `x2tune.mem_short`.  A refusal fails the container, which the kubelet
runs again with a growing delay.  The kubelet admits the pod against the pool it read at
its own start, before `tune` runs, and rejects a pod that asks more pages than that pool
held (`OutOfhugepages-2Mi`).  A node pod that does not run names why in each condition that
waits on its node: the pod's rejection, or the message of each init container that failed.

`spec.node.tlsconf` names the `x2db.tlsconf` row of the node's TLS files, `instance` or
`instanceanon`, whose files are `/instance/tls`; empty, the default, serves no TLS.  With
a row, x2sup gets `-tlsconf:<row>`, and the node pod mounts the Secret
`<name>-tls-<host>` read-only at `/instance/tls`.  kubex2 makes no such Secret: the
deploy's `eks-cluster.yml` writes it from the files of `tls.yml`
([Serve TLS and make the users](/txt/x2sdk/guides/deploy-eks.md#serve-tls-and-make-the-users)).
Every dial that carries root's token goes to a gateway's ctrl address: `x2diag gateway`
and `x2cli` from kubex2's pod (steps `Gateways`, `Oidc`, `Users`), and the `x2read` of a
replaced node's `join` container.  With a row they dial the `x2s` ctrl port over TLS:
kubex2 writes `ca.crt` of Secret `<name>-tls-<host of node 0>` at the `cafile` of
`x2db.tlsconf` row `clusterca`, under its working directory, and dials with that row,
and `join` dials with the node's own row.  Without a row the cluster serves no TLS, they
dial the `x2` ctrl port with `-tlsconf:cleartext`, and root's token crosses the network
in cleartext.

`spec.node.apps` lists the programs every node pod carries, `{name: <name>, image:
<image>}`, as the cluster file's `apps` states them, which `eks-cluster.yml` copies.  Per
app the node pod gets an emptyDir `app-<name>`, an init container `app-<name>` that runs
the image as root and copies its `/app` there, and a read-only mount of it at
`/opt/apps/<name>` in the node container
([Put programs on the nodes and declare userprocs](/txt/x2sdk/guides/cluster.md#put-programs-on-the-nodes-and-declare-userprocs)).
A name outside 1 to 59 lowercase letters, digits and inner dashes, a name given twice and
an app with no image are refused (`kubex2.bad_app`, `kubex2.dup_app`, `kubex2.no_app_image`).

`spec.network.enis` has one entry per host, with the MAC of the host's ENI on each x2
network (`{host: h1, ctrl: <mac>, int: <mac>, ext: <mac>}`), and `spec.network.subnets`
one entry per zone, with each network's subnet there (`{zone: us-east-2a, ctrl: <cidr>,
int: <cidr>, ext: <cidr>}`): lists, not maps, since the CRD's JSON is read by
amc-generated readers, which read no maps.  Field `int_` of `kubex2.Eni` and `kubex2.Subnet`
is JSON key `int`, so their Json cfmt is Extern (cpp/kubex2/crd.cpp).

`spec.network.mode` is `host`, its one value: the node pod runs on the host network of
an instance that carries the host's x2 ENIs, and its hostnet init container finds each
ENI by the MAC in `spec.network.enis`, names it after its network, and gives it its
address, MTU and a routing table of its own.  The node pod's affinity names the Node
labels `x2.algox2.com/cluster=<topology>`, `x2.algox2.com/host=<host>` and
`x2.algox2.com/netmode=host`, which the EKS root `x2sdk/conf/tofu/eks` sets.

Every `-resync` seconds kubex2 lists the X2Clusters and visits each.  A visit reads the
cluster's objects from the API, then runs the rows of `kubex2db.step` in rank order.  Each
step decides from what was read, acts at most once, and sets its condition.  A cluster
being deleted runs no step: Kubernetes deletes the objects it owns.

- `Plan`: run x2topo of kubex2's own release on the cluster file, three times:
  `-check -printssim` prints the topology's rows, `-check -printssim -f:json` prints the same
  rows as JSON, one object per row, and `-printcfg -hosts -all -f:json` prints the cluster
  file with its machines as one JSON object (each network's cidr, each host's addresses and
  drives).  kubex2 reads the two JSON texts into tables of its own: the topology's name,
  each node's index, zone, huge-page and shared-memory sizes, and each gateway port's port
  and address.  The ssim text goes unread to the x2 tools kubex2 runs and to each pod's
  `/instance/topo.ssim`.  kubex2 names none of x2topo's types and loads none of their
  ssimfiles, so x2topo's output is all kubex2 knows of hosts, addresses, drives, sizes and
  ports.  When x2topo refuses the file, the condition `PlanRefused` carries its message and
  the visit stops.
- `Genesis`: run `x2fs -create` once and keep the
  instance and the first tokens in Secrets.  The `<name>-genesis` Secret is written last;
  while it exists there is no second genesis, and a node claim without it stops kubex2.
- `Apply`: server-side apply each object whose hash annotation differs from the render.
- `Override`: apply each changed entry of `spec.overrides` (see below), and take back
  the fields of a removed one.
- `Gateways`: run `x2diag gateway` as a child, with the
  console's instance and root's token, and read its rows.  x2diag sends `node -ssim` through
  each gateway alone, one after another, each bounded by 5 s, and judges each gateway
  `answers`, `silent` (no answer while x2 records its node up: the defect below) or `down`,
  and each node's x2 state.  The child as a whole gets 5 s per gateway, 15 s for its config
  reads and 10 s more; before the genesis Secrets exist no x2diag runs and every gateway is
  `down`.  The condition is True when every gateway answers, else False, reason `Silent`
  naming each silent gateway (the phase is then `Degraded`), or `Down` (a node down).
  kubex2 restarts nothing for a silent gateway.  `status.nodes[].gateways` holds each
  gateway's state and since when it holds it.  The first answering gateway takes the
  visit's later commands (`Oidc`, `Users`).
- `Replace`: bring a node back with empty drives once per new token of `spec.replace`,
  one node at a time (below).
- `Roll`: when a node's pod runs an older template, such as one with an older
  `spec.image.server`, delete one such pod, and the next only after every node is well:
  x2 reports it up and each of its gateways answers.  A node runs a new build beside its
  peers' older one while the build speaks the message layout the genesis was written in;
  a build of another message layout stops on its node with `message layout conflict`, and
  the roll holds there.  A
  stale node that is the only one unwell (down, or a gateway silent) is restarted first:
  a restart is what fixes a template that broke it, or a silent gateway.  Any other
  unwell node holds the roll.
- `Oidc`: when `spec.oidc` names an issuer or a user of `spec.users` names one in `oidc`,
  wait until every node is up, read x2's issuers and users (`x2cli oidc` and `user` as
  root), keep each issuer of `spec.oidc` that x2 holds as it is, and create each one it lacks.
- `Users`: make each missing user of `spec.users`, one per visit, once every node is up.
  kubex2 creates the user when x2 lacks it, joins its `roles` (comma-separated) and
  revokes the token `user -create` prints, which has every verb and no end.  A user with
  no `oidc` is missing while Secret `<name>-user-<user>` does not exist; kubex2 mints a
  token with the entry's `perm` and `ttl` into it, and a Secret that exists is kept.  A
  user with `oidc` logs in with that issuer's JWT: it is missing while x2 lacks it, and
  gets no token and no Secret.
- `Ready`: every node pod ready, every node up in x2, and every gateway answers.  It is
  set even when an earlier step ended the visit, from that visit's x2diag.

#### Silent gateways
<a href="#silent-gateways"></a>
An x2 gateway can stop answering commands while x2 still records its node up: after some
node pod restarts on EKS, a gateway raised `cmd_stall@member.node-<j>.x2gw-<i>-0/0.0-read`,
every command through it timed out and its data port reset connections, and it did not
clear on its own.  The pod's readiness probe (a TCP connect to the ctrl port) still passes,
so only a command shows it, and x2diag's gateway diagnostic is that command.  kubex2
reports a silent gateway in condition `Gateways` and in `Ready`, and holds a roll on it,
except that a stale node whose gateway is the only unwell one is restarted by the roll.

#### Replacing a node: spec.replace
<a href="#replacing-a-node-spec-replace"></a>
A node whose drives are gone, or hold a store to throw away, comes back empty under the
same identity: it starts from the genesis, takes the cluster's rows from its peers, and its
stores refill from the other copies.  That needs a surviving majority and a second copy, so
kubex2 starts a replace only on three nodes or more, with every other node up, and on csi
storage, where it empties the drives by deleting their claims.  Otherwise condition
`Replaced` is False, reason `Refused`, naming why, and nothing changes; the replace starts
once the cause is gone.

```yaml
replace:
  - node: 2        # the node's index in the cluster file
    token: disk-1  # any text; each new value replaces the node once
```

`status.nodes[].replaced` holds the token of the node's last finished replace, so the same
token again does nothing.  A replace is a run of acts over visits, each recorded as an Event:

- `mark`: write ConfigMap `<name>-replace-n<i>` with the token, the other nodes' gateways
  and the node's claims, each by name and uid.
- `wipe`: delete those claims and the node's pod.  The claims go once the pod is gone,
  and the StatefulSet makes the pod and new, empty claims.  A pod the StatefulSet made
  before the old claims were gone has no instance claim, and kubex2 deletes it again.
- The new pod's `join` init container, after `seed` has copied the genesis in, reads
  `/sys/cmd` from the other nodes' gateways into `x2fs/sys/cmd.join` and records the
  token in the instance directory, before the node container starts x2sup.  So the node
  takes every row written since the genesis (a node admitted, maxpayload raised).
- `done`: the pod is Ready and x2 records the node up: the status records the token.
- `unmark`: delete the ConfigMap.

The phase is `Replacing` until the node is up.  A replace has run only in comptest
`kubex2.Replace`, never on EKS.

#### Overrides
<a href="#overrides"></a>
`spec.overrides` changes what kubex2 does not set on its objects.  Each entry names a target
and a partial object:

```yaml
overrides:
  - target: node            # every node's StatefulSet
    object:
      spec: {template: {spec: {initContainers: [{name: hello, image: busybox, command: [true]}]}}}
  - target: all             # every object kubex2 applies
    object: {metadata: {labels: {team: data}}}
  - target: service/ext
    object: {metadata: {annotations: {example.com/lb: internal}}}
```

Targets: `all` (every object kubex2 applies), `node` (every node's StatefulSet), `node/<i>`
(node i's), `console` (the console Deployment), `service/ctrl`, `service/ext` and
`service/console`.  A target listed twice, or naming no planned node, is refused
(condition `Overrides`, reason `BadOverride`).

kubex2 reads none of an override's object.  After applying its own object (server-side
apply, manager `kubex2`, with force), it applies each override of a target covering the
object as its own field manager, `kubex2-overrides-<target>` with `/` as `-`, without
force.  The API server merges them: lists merge by their keys, so containers, init
containers and volumes merge by name.  Each override also sets annotation
`x2.algox2.com/override-<target>` to its hash; an unchanged hash is not applied again.

- An override that sets a field kubex2 sets (the node container's `args`, say) is refused
  by the server with 409, and nothing changes: condition `Overrides` is False with
  reason `OverrideConflict` and the server's message, which names the field.  Any other
  refusal is reason `OverrideRejected` with the server's message.  Later steps go on;
  the refused object stays as it was.
- Removing an override applies its manager's empty object, so the server drops every
  field only that override set.
- An override of a node's pod template changes the StatefulSet's template, so the pods
  restart one at a time as any other change does.
- kubex2 does not order list elements: an added init container runs after kubex2's own
  (seed, hostnet, tune, join).
- `all` covers the objects, not the pods their templates make: a label for the pods
  goes in `spec.template.metadata` of a `node` override.

`kubex2 -crd` prints the CRD; its schema comes from the fields of `kubex2.Spec` and
`kubex2.Status`, which also read and write the object.  `kubex2 -render -cr:<file>` prints
the objects of one X2Cluster without an API server.  `kubex2 -health -cr:<file> -world:<file>`,
with `kubex2.Wnode` rows (a node's pod and replace view), the rows `x2diag gateway` prints
(`report.x2diag_gw`, `report.x2diag_node`, `report.x2diag_gwhealth`), which step `Gateways`
reads the same way, and x2's issuers and users as x2cli prints them (`x2db.oidc`,
`x2rest.User` rows), prints what steps Gateways, Replace, Roll, Oidc and Ready decide.  The
controller's own chart is
x2sdk/conf/k8s/chart/kubex2.

The CRD reaches a cluster from that chart's `crds/x2cluster.yaml`, which the comptest
`kubex2.Crd` keeps equal to what `kubex2 -crd` prints.  Helm installs `crds/` only when it
first installs the chart, so the deploy guide applies the file with
`kubectl apply --server-side` before each `helm upgrade --install`
([Install kubex2](/txt/x2sdk/guides/deploy-eks.md#install-kubex2)), and a release whose
`kubex2.Spec` has a new field gets it into the API server's schema.

#### Write access to X2Clusters
<a href="#write-access-to-x2clusters"></a>
WARNING: whoever may create or patch an X2Cluster may have kubex2 run any workload in the
X2Cluster's namespace.  kubex2 applies its objects under its own role, which may create
StatefulSets, Deployments and Services in the namespaces it watches, and the X2Cluster
picks what they run: the spec alone names the images and `hostPath` directories of pods
that run as root with `NET_ADMIN` on the host network, and `spec.overrides` adds any
container, volume or `securityContext` to them.  The node pods need a namespace that
admits privileged pods, so the namespace's Pod Security level limits none of this.

- Grant `create`, `update` and `patch` on `x2clusters` only to a subject that may create
  privileged pods in the same namespace.
- Install the chart with `watchNamespace` set to the one namespace of the X2Clusters, so
  kubex2 gets a Role there in place of a ClusterRole, and an X2Cluster in any other
  namespace makes nothing.  The namespace must exist before the install, since the chart
  puts the Role in it.

#### Static pods
<a href="#static-pods"></a>

The kubelet runtime of the ssh deploy (x2sdk/conf/deploy/run-kubelet.yml) runs each
host's containers as static pods, and `kubex2 -staticpod` prints them on the deploy
machine from the cluster file, with no API.  The node's pod and the console's come from
the functions that make the node StatefulSet's pod and the console Deployment's, so a
node runs the same container in both deploys; the static pod adds only what its host
holds:

- `node`: the pod `x2-<cluster>` of the node on `-host`: host network, the instance
  directory `/srv/x2/<cluster>` and the drives' mounts as hostPath volumes, and with
  `-tlsconf`, which sets `spec.node.tlsconf`, x2sup's `-tlsconf` and `/srv/x2/<cluster>/tls`
  read-only at `/instance/tls`; the node's own huge pages as its `hugepages-2Mi`, which
  the kubelet grants only from the pool it started with, so a `-poolkb` short of them is
  refused as `kubex2.pool_short`; and each
  `-app:<name>=<image>`, an app of `spec.node.apps`, which run-kubelet.yml passes for each
  of the cluster file's `apps`.
- `tune`: the pod `x2tune`, run once before the node's: x2tune, privileged, sizes the
  pool and tunes the interfaces for the node from `/instance/x2tune.ssim`.
- `console`: the pod `x2ui-<cluster>`, x2ui on port `-port` over the instance directory.

```
kubex2 -staticpod:node -cfg:x2sdk/conf/cluster/aws-amd64-4p.yaml -host:h1 -image:<registry>/x2-server:<version>
```

### Options
<a href="#options"></a>
#### -in -- Input directory or filename; empty loads nothing
<a href="#-in"></a>

kubex2 loads only the `dmmeta.field` and `dmmeta.fconst` rows of `-in`, which `-crd` reads.

#### -crd -- Print the X2Cluster CRD from the kubex2 ctypes of -in, and exit
<a href="#-crd"></a>

#### -render -- Plan the X2Cluster of -cr and print the objects kubex2 would apply, then exit
<a href="#-render"></a>

#### -cr -- (with -render) an X2Cluster as JSON
<a href="#-cr"></a>

#### -apiserver -- Kubernetes API URL; empty: the in-cluster service
<a href="#-apiserver"></a>

#### -tokenfile -- Bearer token file; empty sends none (kubectl proxy)
<a href="#-tokenfile"></a>

#### -cafile -- CA of the API server
<a href="#-cafile"></a>

#### -ns -- Reconcile the X2Clusters of this namespace; empty: every namespace
<a href="#-ns"></a>

#### -resync -- Seconds between passes over the clusters
<a href="#-resync"></a>

#### -once -- One pass, then exit
<a href="#-once"></a>

#### -workdir -- Directory for x2topo's rows and the genesis; tokens pass through here
<a href="#-workdir"></a>

#### -world -- (with -health, -render) Wnode, x2diag gateway, x2db.oidc, x2rest.User rows
<a href="#-world"></a>

#### -health -- Print what Gateways, Replace, Roll, Oidc, Ready decide for -cr in -world; exit
<a href="#-health"></a>

#### -staticpod -- Print static pod node, tune or console of -host of cluster file -cfg; exit
<a href="#-staticpod"></a>

#### -cfg -- The cluster file; with -render or -health, it replaces spec.cluster of -cr
<a href="#-cfg"></a>

With `-staticpod`, kubex2 plans this file.  With `-render` or `-health`, the
file's text takes the place of the X2Cluster's `spec.cluster`, so a check of a
sample cluster reads the sample itself:

```bash
kubex2 -render -cr:test/kubex2/aws4-host.cr.json -cfg:x2sdk/conf/cluster/aws-amd64-4.yaml -workdir:temp/kubex2
```

#### -host -- (with -staticpod) the host of the cluster file the pod runs on
<a href="#-host"></a>

#### -image -- (with -staticpod) the pod's image
<a href="#-image"></a>

#### -tlsconf -- (with -staticpod:node) x2db.tlsconf row of /instance/tls; empty: none
<a href="#-tlsconf"></a>

#### -app -- (with -staticpod:node) An app of spec.node.apps, <name>=<image>; repeat for each
<a href="#-app"></a>

#### -port -- (with -staticpod:console) the console's port
<a href="#-port"></a>

#### -poolkb -- (with -staticpod:node) the host's huge-page pool in kB; 0 skips the check
<a href="#-poolkb"></a>

run-kubelet.yml passes the pool `/proc/meminfo` reports.  The node's pod asks for its
node's own pages, and kubex2 refuses a pool that holds fewer as `kubex2.pool_short`, since
the kubelet would not admit the pod.
