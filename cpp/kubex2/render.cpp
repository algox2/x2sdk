// Copyright (C) 2026 AlgoX2 Corp
//
// License: Apache
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Target: kubex2 (exe) -- Kubernetes controller for x2: runs X2Cluster objects
// Exceptions: yes
// Source: cpp/kubex2/render.cpp
//
// The objects of a cluster, rendered from its spec and its plan's rows, with the X2Cluster
// as owner: kubex2 is the one install of the nodes on Kubernetes.  Each object is an FObj row holding its
// JSON and a digest of it; the Apply step sends the ones whose digest the live object
// does not carry.  Rendered: per node a StatefulSet; the ctrl and ext Services with their EndpointSlices and the PodDisruptionBudget; the
// console.  Not rendered here: the genesis, token and user Secrets (steps Genesis and Users
// create them once, with no owner, so deleting the X2Cluster keeps the cluster's identity),
// the StorageClasses (cluster-scoped: the kubex2 chart makes them), and each node's TLS
// Secret <cluster>-tls-<host>, which the deploy writes from tls.yml's files and the node
// pod mounts when spec.node.tlsconf names a row.
// The same functions make the static pods the kubelet of the ssh target runs (StaticPod):
// NodeSpec makes the node's pod, with the cluster file's apps, and ConsoleSpec the console's
// in both targets, and each target adds only its own storage, network, placement and init
// containers.

#include "include/algo.h"
#include "include/kubex2.h"

#include "include/lib_json.h"

// -----------------------------------------------------------------------------

// A new object under P (key K; an array's element has no key).
static lib_json::FNode &Obj(lib_json::FNode *p, strptr k = strptr()) {
    return lib_json::NewObjectNode(p, k);
}
// A new array under P.
static lib_json::FNode &Ary(lib_json::FNode *p, strptr k = strptr()) {
    return lib_json::NewArrayNode(p, k);
}
// String, number and boolean V under P.
static void Str(lib_json::FNode *p, strptr k, strptr v) {
    lib_json::NewStringNode(p, k, v);
}
static void Num(lib_json::FNode *p, strptr k, i64 v) {
    lib_json::NewNumberNode(p, k, tempstr() << v);
}
static void Flag(lib_json::FNode *p, strptr k, bool v) {
    lib_json::NewBoolNode(p, k, v);
}

// The labels of every object: app.kubernetes.io/name: x2 and app.kubernetes.io/instance: <cluster>
static void Labels(lib_json::FNode &labels, kubex2::FCluster &cluster) {
    Str(&labels, "app.kubernetes.io/name", "x2");
    Str(&labels, "app.kubernetes.io/instance", cluster.name);
}

// -----------------------------------------------------------------------------

// The metadata of an object Begin started.
static lib_json::FNode *Meta(lib_json::FNode &root) {
    return lib_json::node_Find(&root, "metadata");
}

// Start an object of KIND named NAME: apiVersion, kind, metadata with the instance labels
// and the X2Cluster as controller owner.  Return the root; Meta finds its metadata.
static lib_json::FNode &Begin(kubex2::FCluster &cluster, strptr kindname, strptr name) {
    kubex2::FKind &kind = kubex2::ind_kind_FindX(kindname);
    kubex2::FKind &crd = kubex2::ind_kind_FindX("X2Cluster");
    lib_json::FNode &root = Obj(NULL);
    Str(&root, "apiVersion", kind.apiver);
    Str(&root, "kind", kind.kind);
    lib_json::FNode *meta = &Obj(&root, "metadata");
    Str(meta, "name", name);
    Str(meta, "namespace", cluster.ns);
    Labels(Obj(meta, "labels"), cluster);
    lib_json::FNode &owner = Obj(&Ary(meta, "ownerReferences"));
    Str(&owner, "apiVersion", crd.apiver);
    Str(&owner, "kind", crd.kind);
    Str(&owner, "name", cluster.name);
    Str(&owner, "uid", cluster.uid);
    Flag(&owner, "controller", true);
    Flag(&owner, "blockOwnerDeletion", true);
    return root;
}

// -----------------------------------------------------------------------------

// Finish object ROOT: digest its text, annotate it with the digest, and keep it as an FObj.
static void End(lib_json::FNode &root) {
    strptr kind = lib_json::strptr_Get(&root, "kind");
    strptr name = lib_json::strptr_Get(&root, "metadata.name");
    tempstr text;
    lib_json::JsonSerialize(&root, text);
    tempstr hash(kubex2::Digest(text));
    lib_json::FNode *meta = lib_json::node_Find(&root, "metadata");
    lib_json::FNode *annot = lib_json::node_Find(meta, "annotations");
    if (!annot) {
        annot = &Obj(meta, "annotations");
    }
    Str(annot, "x2.algox2.com/hash", hash);
    kubex2::FObj &obj = kubex2::obj_Alloc();
    obj.obj = tempstr() << kind << "/" << name;
    obj.p_kind = &kubex2::ind_kind_FindX(kind);
    obj.name = name;
    obj.hash = hash;
    obj.body = lib_json::JsonSerializeDelete(root);
    vrfy(kubex2::obj_XrefMaybe(obj), tempstr() << "kubex2.dup_obj" << Keyval("obj", obj.obj));
}

// -----------------------------------------------------------------------------

// The 2 MiB pages node NODE maps, ceil(hugemb × 10^6 / 2097152): the count x2tune reserves
// for the node in the host's pool (x2tune NodeCpus rounds each node so before it sums them).
// 0 for a node whose processes map no huge page, as a perf N heap maps ordinary pages.
static u64 HugePages(kubex2::FX2node &node) {
    return (u64(node.hugemb) * 1000000 + 2097151) / 2097152;
}

// The pod of node NODE asks for huge pages: its processes map some (HugePages).
static bool HugeQ(kubex2::FX2node &node) {
    return HugePages(node) > 0;
}

// The hugepages-2Mi node NODE's pod asks for: exactly its pages, in MiB.
static tempstr HugeAsk(kubex2::FX2node &node) {
    return tempstr() << (HugePages(node) * 2) << "Mi";
}

// The node serves TLS: spec.node.tlsconf names instance or instanceanon, the x2db.tlsconf rows
// whose files are /instance/tls.  Then every dial that carries root's token (x2cli, x2diag,
// the join's x2read) goes to a gateway's x2s-ctrl port over TLS.  Throws on another value.
bool kubex2::TlsQ(kubex2::FCluster &cluster) {
    strptr t = cluster.spec.node.tlsconf;
    vrfy(t == "" || t == "instance" || t == "instanceanon", tempstr() << "kubex2.bad_tlsconf" << Keyval("tlsconf", t)
         << Keyval("comment", "spec.node.tlsconf is instance, instanceanon or empty"));
    return t != "";
}

// A drive's size for Kubernetes: the cluster file's 100G is 100Gi.
static tempstr K8sSize(strptr size) {
    tempstr ret(size);
    char c = elems_N(size) ? size.elems[elems_N(size) - 1] : 0;
    if (elems_N(size) >= 2 && algo_lib::DigitCharQ(size.elems[0]) && (c == 'K' || c == 'M' || c == 'G' || c == 'T' || c == 'P')) {
        ret << "i";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// The MAC of HOST's ENI on NET, lowercase, from HOST's entry of spec.network.enis.  Throws
// when missing or not a MAC.
static tempstr Mac(kubex2::FCluster &cluster, strptr host, strptr net) {
    tempstr ret;
    ind_beg(kubex2::Network_enis_curs, eni, cluster.spec.network) if (eni.host == host) {
        ret = kubex2::EniMac(eni, net);
    }ind_end;
    vrfy(ret != "", tempstr() << "kubex2.no_mac" << Keyval("host", host) << Keyval("net", net)
         << Keyval("comment", "spec.network.enis has no MAC for this host on this network"));
    for (int i = 0; i < ch_N(ret); i++) {
        ret.ch_elems[i] = algo::ToLower(ret.ch_elems[i]);
    }
    bool ok = ch_N(ret) == 17;
    for (int i = 0; ok && i < 17; i++) {
        char c = ret.ch_elems[i];
        ok = (i % 3 == 2) ? c == ':' : (algo_lib::DigitCharQ(c) || (c >= 'a' && c <= 'f'));
    }
    vrfy(ok, tempstr() << "kubex2.bad_mac" << Keyval("host", host) << Keyval("net", net) << Keyval("mac", ret));
    return ret;
}

// The subnet of NET for a node in ZONE: the zone's entry of spec.network.subnets when the
// list is not empty (every zone must be listed, with every network), else the network's cidr.
tempstr kubex2::ZoneSubnet(kubex2::FCluster &cluster, strptr zone, strptr net) {
    strptr cidr = kubex2::NetCidr(net);
    vrfy(cidr != "", tempstr() << "kubex2.no_cidr" << Keyval("net", net));
    tempstr ret;
    bool any = false;
    ind_beg(kubex2::Network_subnets_curs, subnet, cluster.spec.network) {
        any = true;
        if (subnet.zone == zone) {
            ret = kubex2::ZoneCidr(subnet, net);
        }
    }ind_end;
    vrfy(!any || ret != "", tempstr() << "kubex2.no_subnet" << Keyval("zone", zone) << Keyval("net", net)
         << Keyval("comment", "spec.network.subnets lists zones, and no subnet of this network in this node's zone"));
    return any ? ret : tempstr(cidr);
}

// The gateway of subnet a.b.c.d/p: a.b.c.(d+1), the VPC router on AWS.
static tempstr Gateway(strptr subnet) {
    strptr addr = Pathcomp(subnet, "/LL");
    u32 last = 0;
    u32_ReadStrptrMaybe(last, Pathcomp(addr, ".RR"));
    return tempstr() << Pathcomp(addr, ".RL") << "." << (last + 1);
}

// -----------------------------------------------------------------------------

// The hostnet init container's script: name
// each of the host's three x2 ENIs after its network by MAC, set its MTU and address, and
// give it a routing table of its own (100 + k) with a rule from its address.
static tempstr HostnetScript(kubex2::FCluster &cluster, kubex2::FX2node &node) {
    tempstr s;
    s << "set -eu\n"
      << "mtu=" << cluster.spec.network.mtu << "\n"
      << "net() {   # <name> <mac> <address> <prefix> <subnet> <gateway> <network cidr> <table>\n"
      << "    name=$1 mac=$2 addr=$3 prefix=$4 subnet=$5 gw=$6 cidr=$7 table=$8 dev=\"\"\n"
      << "    for d in /sys/class/net/*; do\n"
      << "        if [ \"$(cat \"$d/address\" 2>/dev/null)\" = \"$mac\" ]; then dev=${d##*/}; break; fi\n"
      << "    done\n"
      << "    if [ -z \"$dev\" ]; then\n"
      << "        echo \"hostnet.missing  net:$name  mac:$mac  comment:\\\"no interface on the host has this MAC\\\"\"\n"
      << "        exit 1\n"
      << "    fi\n"
      << "    if [ \"$dev\" != \"$name\" ]; then\n"
      << "        ip link set dev \"$dev\" down\n"
      << "        ip link set dev \"$dev\" name \"$name\"\n"
      << "    fi\n"
      << "    ip link set dev \"$name\" mtu \"$mtu\"\n"
      << "    ip link set dev \"$name\" up\n"
      << "    ip addr replace \"$addr/$prefix\" dev \"$name\" valid_lft forever preferred_lft forever\n"
      << "    ip route replace \"$subnet\" dev \"$name\" scope link table \"$table\"\n"
      << "    ip route replace default via \"$gw\" dev \"$name\" table \"$table\"\n"
      << "    if ! ip rule show | grep -q \"from $addr lookup $table\"; then\n"
      << "        ip rule add from \"$addr/32\" lookup \"$table\" priority \"$table\"\n"
      << "    fi\n"
      << "    if [ \"$cidr\" != \"$subnet\" ]; then\n"
      << "        ip route replace \"$cidr\" via \"$gw\" dev \"$name\"\n"
      << "        ip route replace \"$cidr\" via \"$gw\" dev \"$name\" table \"$table\"\n"
      << "    fi\n"
      << "    echo \"hostnet.$name  was:$dev  mac:$mac  addr:$addr/$prefix  mtu:$mtu  table:$table\"\n"
      << "}";
    const char *nets[3] = {"ctrl", "int", "ext"};
    for (int k = 0; k < 3; k++) {
        tempstr subnet(kubex2::ZoneSubnet(cluster, node.zone, nets[k]));
        s << "\nnet " << nets[k] << " " << Mac(cluster, node.host, nets[k]) << " " << kubex2::HostAddr(node.host, nets[k])
          << " " << Pathcomp(subnet, "/RR") << " " << subnet << " " << Gateway(subnet) << " " << kubex2::NetCidr(nets[k])
          << " " << (100 + k);
    }
    s << "\n";
    return s;
}

// -----------------------------------------------------------------------------

// The port of node 0's first x2-ctrl gateway, which the readiness probe and x2cli dial.
i32 kubex2::CtrlPort() {
    i32 ret = 0;
    tempstr prefix(tempstr() << TopoName() << ".x2gw-0-");
    ind_beg(_db_gwport_curs, gwport, _db) if (ret == 0 && StartsWithQ(gwport.gwport, prefix)
                                              && StartsWithQ(Pathcomp(gwport.gwport, "/LR"), "x2-ctrl-")) {
        ret = gwport.port;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// A container's securityContext with no privileges: the console's and its seed's.
static void Unprivileged(lib_json::FNode &c) {
    lib_json::FNode &sc = Obj(&c, "securityContext");
    Flag(&sc, "allowPrivilegeEscalation", false);
    Str(&Ary(&Obj(&sc, "capabilities"), "drop"), "", "ALL");
    Str(&Obj(&sc, "seccompProfile"), "type", "RuntimeDefault");
}

static void Mount(lib_json::FNode &mounts, strptr name, strptr path, bool ro = false) {
    lib_json::FNode &m = Obj(&mounts);
    Str(&m, "name", name);
    Str(&m, "mountPath", path);
    if (ro) {
        Flag(&m, "readOnly", true);
    }
}

// -----------------------------------------------------------------------------

// Whether NAME suits an app: 1 to 59 lowercase letters, digits and dashes, starting and
// ending with a letter or digit, so that volume app-<name> is a DNS label.
static bool AppNameQ(strptr name) {
    bool ok = elems_N(name) >= 1 && elems_N(name) <= 59;
    for (int i = 0; ok && i < elems_N(name); i++) {
        char c = name.elems[i];
        bool edge = i == 0 || i == elems_N(name) - 1;
        ok = algo_lib::LowerCharQ(c) || algo_lib::DigitCharQ(c) || (c == '-' && !edge);
    }
    return ok;
}

// The apps of spec.node.apps in pod spec POD: per app an emptyDir app-<name> in VOLS, an
// init container app-<name> that copies its image's /app there as root (cp -a keeps the
// image's owners and modes), and a read-only mount at /opt/apps/<name> in MOUNTS, the node
// container's: a confined userproc's jail reads /opt.  Throw on an app with no image, a name
// AppNameQ refuses, or a name twice.
static void AppSpec(kubex2::FCluster &cluster, lib_json::FNode &pod, lib_json::FNode &mounts, lib_json::FNode &vols) {
    kubex2::Spec &spec = cluster.spec;
    lib_json::FNode *inits = lib_json::node_Find(&pod, "initContainers");
    if (!inits && apps_N(spec.node) > 0) {
        inits = &Ary(&pod, "initContainers");
    }
    ind_beg(kubex2::Nodeopt_apps_curs, app, spec.node) {
        vrfy(AppNameQ(app.name), tempstr() << "kubex2.bad_app" << Keyval("app", app.name)
             << Keyval("comment", "an app's name is 1 to 59 lowercase letters, digits and inner dashes"));
        vrfy(app.image != "", tempstr() << "kubex2.no_app_image" << Keyval("app", app.name)
             << Keyval("comment", "give the app an image whose /app holds the program"));
        for (int i = 0; &apps_qFind(spec.node, i) != &app; i++) {
            vrfy(apps_qFind(spec.node, i).name != app.name, tempstr() << "kubex2.dup_app" << Keyval("app", app.name)
                 << Keyval("comment", "name each app once"));
        }
        tempstr volname(tempstr() << "app-" << app.name);
        lib_json::FNode &c = Obj(inits);
        Str(&c, "name", volname);
        Str(&c, "image", app.image);
        Str(&c, "imagePullPolicy", spec.image.pullPolicy);
        lib_json::FNode &sc = Obj(&c, "securityContext");
        Num(&sc, "runAsUser", 0);
        Flag(&sc, "allowPrivilegeEscalation", false);
        lib_json::FNode &cmd = Ary(&c, "command");
        Str(&cmd, "", "/bin/sh");
        Str(&cmd, "", "-ec");
        Str(&cmd, "", "cp -a /app/. /copy/\necho copy.done\n");
        Mount(Ary(&c, "volumeMounts"), volname, "/copy");
        Mount(mounts, volname, tempstr() << "/opt/apps/" << app.name, true);
        lib_json::FNode &v = Obj(&vols);
        Str(&v, "name", volname);
        Obj(&v, "emptyDir");
    }ind_end;
}

// -----------------------------------------------------------------------------

// The node container NAME of node NODE in pod spec POD, with the grace period of its stop
// and the volumes every target sources alike: /dev/shm, a memory emptyDir of the node's
// shm (the node's IPC stays its own); /etc/x2.d from the host; the huge-page emptyDir.
// With huge pages (HugeQ) the container asks its exact pages (HugeAsk) as hugepages-2Mi,
// mounts the huge-page emptyDir and gets the hugetlb limit of that ask; with none it asks,
// mounts and maps none.  Its memory request is its shm and 1 GiB either way, since memmb
// bounds a node without perf and is no need.
// With spec.node.tlsconf (TlsQ) x2sup gets -tlsconf, and the container mounts volume tls
// read-only at /instance/tls, where the x2db.tlsconf rows of the deploy name the files.
// The apps of spec.node.apps follow (AppSpec), after the target's own init containers.
// Return the pod's volumes, to which the target adds instance, data-<k> and tls, which
// the container mounts.
static lib_json::FNode &NodeSpec(kubex2::FCluster &cluster, kubex2::FX2node &node, lib_json::FNode &pod, strptr name) {
    kubex2::Spec &spec = cluster.spec;
    bool huge = HugeQ(node);
    vrfy(spec.image.server != "", "kubex2.no_image  comment:\"set spec.image.server\"");
    Num(&pod, "terminationGracePeriodSeconds", spec.node.terminationGracePeriodSeconds);
    lib_json::FNode &c = Obj(&Ary(&pod, "containers"));
    Str(&c, "name", name);
    Str(&c, "image", spec.image.server);
    Str(&c, "imagePullPolicy", spec.image.pullPolicy);
    lib_json::FNode &args = Ary(&c, "args");
    Str(&args, "", "bin/x2sup");
    Str(&args, "", "-initdir:/instance");
    Str(&args, "", tempstr() << "-proc:" << kubex2::TopoName() << ".x2sup-" << node.idx << "-0");
    if (kubex2::TlsQ(cluster)) {
        Str(&args, "", tempstr() << "-tlsconf:" << spec.node.tlsconf);
    }
    if (env_N(spec.node)) {
        lib_json::FNode &env = Ary(&c, "env");
        ind_beg(kubex2::Nodeopt_env_curs, e, spec.node) {
            lib_json::FNode &v = Obj(&env);
            Str(&v, "name", e.name);
            Str(&v, "value", e.value);
        }ind_end;
    }
    lib_json::FNode &sc = Obj(&c, "securityContext");
    Num(&sc, "runAsUser", 0);
    Flag(&sc, "privileged", false);
    Str(&Obj(&sc, "seccompProfile"), "type", spec.node.seccomp);
    lib_json::FNode &add = Ary(&Obj(&sc, "capabilities"), "add");
    Str(&add, "", "NET_RAW");
    Str(&add, "", "NET_BIND_SERVICE");
    Str(&add, "", "IPC_LOCK");
    Str(&add, "", "NET_ADMIN");
    lib_json::FNode &res = Obj(&c, "resources");
    Str(&Obj(&res, "requests"), "memory", tempstr() << (node.shmmb + spec.node.shmHeadroomMi + 1024) << "Mi");
    if (huge) {
        Str(&Obj(&res, "limits"), "hugepages-2Mi", HugeAsk(node));
    }
    lib_json::FNode &probe = Obj(&c, "readinessProbe");
    lib_json::FNode &tcp = Obj(&probe, "tcpSocket");
    Str(&tcp, "host", kubex2::HostAddr(node.host, "ctrl"));
    i32 ctrlport = kubex2::CtrlPort();
    vrfy(ctrlport != 0, "kubex2.no_ctrlport  comment:\"the plan has no x2-ctrl gateway on node 0\"");
    Num(&tcp, "port", ctrlport);
    Num(&probe, "periodSeconds", 5);
    lib_json::FNode &mounts = Ary(&c, "volumeMounts");
    Mount(mounts, "instance", "/instance");
    if (kubex2::TlsQ(cluster)) {
        Mount(mounts, "tls", "/instance/tls", true);
    }
    Mount(mounts, "shm", "/dev/shm");
    if (spec.node.x2dHostPath != "") {
        Mount(mounts, "x2d", "/etc/x2.d", true);
    }
    if (huge) {
        Mount(mounts, "huge", "/mnt/huge");
    }
    ind_beg(kubex2::_db_drive_curs, drive, kubex2::_db) if (drive.host == node.host) {
        Mount(mounts, tempstr() << "data-" << (drive.idx + 1), drive.mount);
    }ind_end;
    lib_json::FNode &vols = Ary(&pod, "volumes");
    lib_json::FNode &shm = Obj(&vols);
    Str(&shm, "name", "shm");
    lib_json::FNode &ed = Obj(&shm, "emptyDir");
    Str(&ed, "medium", "Memory");
    Str(&ed, "sizeLimit", tempstr() << (node.shmmb + spec.node.shmHeadroomMi) << "Mi");
    if (spec.node.x2dHostPath != "") {
        lib_json::FNode &v = Obj(&vols);
        Str(&v, "name", "x2d");
        lib_json::FNode &hp = Obj(&v, "hostPath");
        Str(&hp, "path", spec.node.x2dHostPath);
        Str(&hp, "type", "DirectoryOrCreate");
    }
    if (huge) {
        lib_json::FNode &v = Obj(&vols);
        Str(&v, "name", "huge");
        Str(&Obj(&v, "emptyDir"), "medium", "HugePages-2Mi");
    }
    AppSpec(cluster, pod, mounts, vols);
    return vols;
}

// The instance directory of a host, <hostPathRoot>/<topo>: the same directory the ssh
// target's deploy copies the instance into.
static tempstr HostDir(kubex2::FCluster &cluster) {
    return tempstr() << cluster.spec.storage.hostPathRoot << "/" << kubex2::TopoName();
}

// hostPath storage: volume instance, the host's instance directory, and a data-<k> volume
// for each drive of host HOST at the drive's mount, into VOLS.
static void HostPathVolumes(kubex2::FCluster &cluster, strptr host, lib_json::FNode &vols) {
    lib_json::FNode &v = Obj(&vols);
    Str(&v, "name", "instance");
    lib_json::FNode &hp = Obj(&v, "hostPath");
    Str(&hp, "path", HostDir(cluster));
    Str(&hp, "type", "DirectoryOrCreate");
    ind_beg(kubex2::_db_drive_curs, drive, kubex2::_db) if (drive.host == host) {
        lib_json::FNode &dv = Obj(&vols);
        Str(&dv, "name", tempstr() << "data-" << (drive.idx + 1));
        lib_json::FNode &dhp = Obj(&dv, "hostPath");
        Str(&dhp, "path", drive.mount);
        Str(&dhp, "type", "Directory");
    }ind_end;
}

// -----------------------------------------------------------------------------

// The join init container's script.  While step Replace replaces the node, ConfigMap
// <cluster>-replace-n<idx> (mounted at /replace, optional) holds the replace's token and
// the other nodes' gateways.  The first start for a token reads /sys/cmd from them into
// x2fs/sys/cmd.join, at the acklevel a record settles at on three nodes or more, so the
// node takes the rows written since the genesis, and records the token in the instance
// directory, so a later start keeps the file.  A failed read fails the container, and
// the kubelet runs it again.  Without the ConfigMap it does nothing.  Root's token goes to
// the other nodes over TLS with the node's own tlsconf when the cluster serves TLS (TlsQ).
static tempstr JoinScript(kubex2::FCluster &cluster) {
    strptr tlsconf = kubex2::TlsQ(cluster) ? strptr(cluster.spec.node.tlsconf) : strptr("cleartext");
    return tempstr() << "tok=$(cat /replace/token 2>/dev/null || true)\n"
                     << "if [ -z \"$tok\" ] || [ \"$tok\" = \"$(cat /instance/replace.token 2>/dev/null || true)\" ]; then\n"
                     << "  echo join.skip\n"
                     << "else\n"
                     << "  X2INITDIR=/instance bin/x2read -r -q -gw:\"$(cat /replace/gw)\" -tlsconf:" << tlsconf << " -acklevel:2 -format:bin -hdr"
                     << " '/sys/cmd@0..eof' > /instance/x2fs/sys/cmd.join.new\n"
                     << "  mv /instance/x2fs/sys/cmd.join.new /instance/x2fs/sys/cmd.join\n"
                     << "  printf '%s' \"$tok\" > /instance/replace.token\n"
                     << "  echo \"join.done  token:$tok  bytes:$(stat -c %s /instance/x2fs/sys/cmd.join)\"\n"
                     << "fi\n";
}

// The rows x2tune reads for the x2 nodes of host HOST, from the plan's rows in their order:
// each x2db.x2node row of the host's nodes, then each x2db.nodeintf and x2db.core row whose
// key is one of them or starts with it and a dot, as the EKS root's join module selects
// x2tune_ssim for the host's user data.
static tempstr HostTuneRows(kubex2::FCluster &cluster, strptr host) {
    tempstr ret;
    for (int pass = 0; pass < 2; pass++) {
        ind_beg(algo::Line_curs, line, cluster.plan) {
            algo::Tuple tuple;
            bool ok = algo::Tuple_ReadStrptrMaybe(tuple, line) && attrs_N(tuple) > 0;
            strptr head = tuple.head.value;
            bool want = ok && (pass == 0 ? head == "x2db.x2node" : (head == "x2db.nodeintf" || head == "x2db.core"));
            if (want) {
                strptr key = attrs_Find(tuple, 0)->value;
                bool mine = false;
                ind_beg(kubex2::_db_x2node_curs, node, kubex2::_db) if (node.host == host) {
                    mine = mine || key == node.x2node || StartsWithQ(key, tempstr() << node.x2node << ".");
                }ind_end;
                if (mine) {
                    ret << line << eol;
                }
            }
        }ind_end;
    }
    return ret;
}

// x2tune's -x2node for the x2 nodes of host HOST: an alternation, (a|b).
static tempstr HostTuneNodes(strptr host) {
    tempstr ret;
    ind_beg(kubex2::_db_x2node_curs, node, kubex2::_db) if (node.host == host) {
        ret << (ret == "" ? "(" : "|") << node.x2node;
    }ind_end;
    ret << ")";
    return ret;
}

// The script of node NODE's tune init container, which runs at every start of the node's
// pod: the StatefulSet (OnDelete) makes the pod only once the old one is gone, so it runs
// after the old node stops and before the new one starts.  It writes the rows of the host's
// x2 nodes from the plan as the host's /etc/x2.d/x2tune.ssim, which the per-boot script also
// reads, then runs x2tune -tuneparam:hugepages from spec.image.server under the host's
// containerd, outside the pod's cgroups: no pod allowance caps it, so it sets the pool to
// exactly the nodes' pages while no process maps one, and refuses (x2tune.mem_short, which
// fails the container) a kept pool the nodes do not fit beside.  Last, no adaptive rx
// moderation on the node's interfaces; that refusal is logged.
// cpp.logicstring: a pod's command is shell; no C++ of kubex2 runs on the host.
static tempstr TuneScript(kubex2::FCluster &cluster, kubex2::FX2node &node) {
    tempstr ctr(tempstr() << "x2tune-n" << node.idx);
    return tempstr() << "set -e\n"
                     << "install -d /host/etc/x2.d /host/mnt/huge\n"
                     << "cat > /host/etc/x2.d/x2tune.ssim.new <<'X2TUNE'\n"
                     << HostTuneRows(cluster, node.host)
                     << "X2TUNE\n"
                     << "mv /host/etc/x2.d/x2tune.ssim.new /host/etc/x2.d/x2tune.ssim\n"
                     << "chroot /host ctr -n k8s.io containers rm " << ctr << " >/dev/null 2>&1 || true\n"
                     << "chroot /host ctr -n k8s.io run --rm --privileged --user 0"
                     << " --mount type=bind,src=/etc/x2.d,dst=/etc/x2.d,options=rbind:rw"
                     << " --mount type=bind,src=/mnt/huge,dst=/mnt/huge,options=rbind:rw "
                     << strptr_ToBash(cluster.spec.image.server) << " " << ctr
                     << " bin/x2tune -tuneparam:hugepages -in:/etc/x2.d/x2tune.ssim -x2node:" << strptr_ToBash(HostTuneNodes(node.host)) << "\n"
                     << "bin/x2tune -tuneparam:intmod -in:/host/etc/x2.d/x2tune.ssim -x2node:" << strptr_ToBash(node.x2node)
                     << " -v || echo \"tune.fail  exit:$?\"\n";
}

// The StatefulSet of node NODE: NodeSpec's pod with the node's
// labels and placement, the seed, hostnet, tune and join init containers, the genesis
// Secret, the optional replace ConfigMap and csi or hostPath storage.
static void RenderNode(kubex2::FCluster &cluster, kubex2::FX2node &node) {
    kubex2::Spec &spec = cluster.spec;
    strptr topo = kubex2::TopoName();
    vrfy(spec.network.mode == "host", tempstr() << "kubex2.bad_mode" << Keyval("mode", spec.network.mode)
         << Keyval("comment", "spec.network.mode is host"));
    bool csi = spec.storage.mode == "csi";
    vrfy(csi || spec.storage.mode == "hostPath", tempstr() << "kubex2.bad_storage" << Keyval("mode", spec.storage.mode));
    tempstr name(tempstr() << cluster.name << "-n" << node.idx);
    tempstr idx(tempstr() << node.idx);
    lib_json::FNode *meta;
    lib_json::FNode &root = Begin(cluster, "StatefulSet", name);
    meta = Meta(root);
    lib_json::FNode *labels = lib_json::node_Find(meta, "labels");
    Str(labels, "app.kubernetes.io/component", "node");
    Str(labels, "x2.algox2.com/node", idx);
    lib_json::FNode &sts = Obj(&root, "spec");
    Num(&sts, "replicas", 1);
    Str(&sts, "serviceName", tempstr() << cluster.name << "-ctrl");
    Str(&Obj(&sts, "updateStrategy"), "type", "OnDelete");
    lib_json::FNode &ret = Obj(&sts, "persistentVolumeClaimRetentionPolicy");
    Str(&ret, "whenDeleted", "Retain");
    Str(&ret, "whenScaled", "Retain");
    lib_json::FNode &sel = Obj(&Obj(&sts, "selector"), "matchLabels");
    Labels(sel, cluster);
    Str(&sel, "x2.algox2.com/node", idx);
    lib_json::FNode &tmpl = Obj(&sts, "template");
    lib_json::FNode &tmeta = Obj(&tmpl, "metadata");
    lib_json::FNode &tl = Obj(&tmeta, "labels");
    Labels(tl, cluster);
    Str(&tl, "app.kubernetes.io/component", "node");
    Str(&tl, "x2.algox2.com/node", idx);
    lib_json::FNode &ta = Obj(&tmeta, "annotations");
    Str(&ta, "x2.algox2.com/ctrl", kubex2::HostAddr(node.host, "ctrl"));
    Str(&ta, "x2.algox2.com/int", kubex2::HostAddr(node.host, "int"));
    Str(&ta, "x2.algox2.com/ext", kubex2::HostAddr(node.host, "ext"));
    lib_json::FNode &pod = Obj(&tmpl, "spec");
    Flag(&pod, "hostNetwork", true);
    Str(&pod, "dnsPolicy", "ClusterFirstWithHostNet");
    lib_json::FNode &exprs = Ary(&Obj(&Ary(&Obj(&Obj(&Obj(&pod, "affinity"), "nodeAffinity"),
                                                "requiredDuringSchedulingIgnoredDuringExecution"), "nodeSelectorTerms")), "matchExpressions");
    // the host's own worker
    struct { const char *key; strptr val; } terms[3] = {{"x2.algox2.com/cluster", topo}, {"x2.algox2.com/host", node.host}, {"x2.algox2.com/netmode", spec.network.mode}};
    for (int i = 0; i < 3; i++) {
        lib_json::FNode &e = Obj(&exprs);
        Str(&e, "key", terms[i].key);
        Str(&e, "operator", "In");
        Str(&Ary(&e, "values"), "", terms[i].val);
    }
    lib_json::FNode &tol = Obj(&Ary(&pod, "tolerations"));
    Str(&tol, "key", "x2.algox2.com/dedicated");
    Str(&tol, "operator", "Equal");
    Str(&tol, "value", topo);
    Str(&tol, "effect", "NoSchedule");
    lib_json::FNode &inits = Ary(&pod, "initContainers");
    {   // seed: copy the genesis into an empty instance directory, once
        lib_json::FNode &c = Obj(&inits);
        Str(&c, "name", "seed");
        Str(&c, "image", spec.image.server);
        Str(&c, "imagePullPolicy", spec.image.pullPolicy);
        Num(&Obj(&c, "securityContext"), "runAsUser", 0);
        lib_json::FNode &cmd = Ary(&c, "command");
        Str(&cmd, "", "/bin/bash");
        Str(&cmd, "", "-ec");
        Str(&cmd, "", "if [ -f /instance/x2fs/X2GUID ]; then\n  echo \"seed.skip  fsid:$(cat /instance/x2fs/X2GUID)\"\nelse\n"
            "  tar -xzf /genesis/instance.tgz -C /instance --no-overwrite-dir\n  echo \"seed.done  fsid:$(cat /instance/x2fs/X2GUID)\"\nfi\n");
        lib_json::FNode &m = Ary(&c, "volumeMounts");
        Mount(m, "instance", "/instance");
        Mount(m, "genesis", "/genesis", true);
    }
    {   // hostnet: name and address the host's three x2 ENIs
        lib_json::FNode &c = Obj(&inits);
        Str(&c, "name", "hostnet");
        Str(&c, "image", spec.node.hostnetImage);
        Str(&c, "imagePullPolicy", spec.image.pullPolicy);
        lib_json::FNode &sc = Obj(&c, "securityContext");
        Num(&sc, "runAsUser", 0);
        lib_json::FNode &caps = Obj(&sc, "capabilities");
        Str(&Ary(&caps, "drop"), "", "ALL");
        Str(&Ary(&caps, "add"), "", "NET_ADMIN");
        lib_json::FNode &cmd = Ary(&c, "command");
        Str(&cmd, "", "/bin/sh");
        Str(&cmd, "", "-c");
        Str(&cmd, "", HostnetScript(cluster, node));
    }
    {   // tune: the host's huge-page pool and the node's interfaces (TuneScript), privileged
        // for the host's / at /host; a failure's log becomes its termination message
        lib_json::FNode &c = Obj(&inits);
        Str(&c, "name", "tune");
        Str(&c, "image", spec.image.server);
        Str(&c, "imagePullPolicy", spec.image.pullPolicy);
        Str(&c, "terminationMessagePolicy", "FallbackToLogsOnError");
        lib_json::FNode &sc = Obj(&c, "securityContext");
        Num(&sc, "runAsUser", 0);
        Flag(&sc, "privileged", true);
        lib_json::FNode &cmd = Ary(&c, "command");
        Str(&cmd, "", "/bin/bash");
        Str(&cmd, "", "-c");
        Str(&cmd, "", TuneScript(cluster, node));
        Mount(Ary(&c, "volumeMounts"), "host", "/host");
    }
    {   // join: a replaced node saves /sys/cmd before x2sup starts (step Replace)
        lib_json::FNode &c = Obj(&inits);
        Str(&c, "name", "join");
        Str(&c, "image", spec.image.server);
        Str(&c, "imagePullPolicy", spec.image.pullPolicy);
        Num(&Obj(&c, "securityContext"), "runAsUser", 0);
        lib_json::FNode &cmd = Ary(&c, "command");
        Str(&cmd, "", "/bin/bash");
        Str(&cmd, "", "-ec");
        Str(&cmd, "", JoinScript(cluster));
        lib_json::FNode &m = Ary(&c, "volumeMounts");
        Mount(m, "instance", "/instance");
        Mount(m, "replace", "/replace", true);
        if (kubex2::TlsQ(cluster)) {   // the join dials with the node's tlsconf, whose files these are
            Mount(m, "tls", "/instance/tls", true);
        }
    }
    lib_json::FNode &vols = NodeSpec(cluster, node, pod, "node");
    if (kubex2::TlsQ(cluster)) {   // the deploy writes the Secret from tls.yml's files of the host
        lib_json::FNode &tv = Obj(&vols);
        Str(&tv, "name", "tls");
        lib_json::FNode &ts = Obj(&tv, "secret");
        Str(&ts, "secretName", tempstr() << cluster.name << "-tls-" << node.host);
        Num(&ts, "defaultMode", 0400);
    }
    lib_json::FNode &hv = Obj(&vols);   // the host's /, for the tune init container
    Str(&hv, "name", "host");
    lib_json::FNode &hhp = Obj(&hv, "hostPath");
    Str(&hhp, "path", "/");
    Str(&hhp, "type", "Directory");
    lib_json::FNode &gv = Obj(&vols);
    Str(&gv, "name", "genesis");
    lib_json::FNode &gs = Obj(&gv, "secret");
    Str(&gs, "secretName", tempstr() << cluster.name << "-genesis");
    Num(&gs, "defaultMode", 0400);
    lib_json::FNode &rv = Obj(&vols);
    Str(&rv, "name", "replace");
    lib_json::FNode &rc = Obj(&rv, "configMap");
    Str(&rc, "name", kubex2::ReplaceName(cluster, node.idx));
    Flag(&rc, "optional", true);
    if (csi) {
        lib_json::FNode &claims = Ary(&sts, "volumeClaimTemplates");
        lib_json::FNode &ic = Obj(&claims);
        Str(&Obj(&ic, "metadata"), "name", "instance");
        lib_json::FNode &is = Obj(&ic, "spec");
        Str(&Ary(&is, "accessModes"), "", "ReadWriteOnce");
        Str(&is, "storageClassName", spec.storage.instanceClassName != "" ? tempstr(spec.storage.instanceClassName)
            : tempstr() << spec.storage.className << "-instance");
        Str(&Obj(&Obj(&is, "resources"), "requests"), "storage", spec.storage.instanceSize);
        ind_beg(kubex2::_db_drive_curs, drive, kubex2::_db) if (drive.host == node.host) {
            vrfy(drive.size != "", tempstr() << "kubex2.no_size" << Keyval("host", drive.host) << Keyval("drive", drive.idx + 1)
                 << Keyval("comment", "a drive of the cluster file needs a size in csi mode"));
            lib_json::FNode &dc = Obj(&claims);
            Str(&Obj(&dc, "metadata"), "name", tempstr() << "data-" << (drive.idx + 1));
            lib_json::FNode &cs = Obj(&dc, "spec");
            Str(&Ary(&cs, "accessModes"), "", "ReadWriteOnce");
            Str(&cs, "storageClassName", spec.storage.className);
            Str(&Obj(&Obj(&cs, "resources"), "requests"), "storage", K8sSize(drive.size));
        }ind_end;
    } else {
        HostPathVolumes(cluster, node.host, vols);
    }
    End(root);
}

// -----------------------------------------------------------------------------

// The ports of net NET under PORTS (an array), each named, with protocol TCP for an
// EndpointSlice (SLICE).  Return how many.
static int SvcPorts(lib_json::FNode *ports, strptr net, bool slice) {
    int n = 0;
    ind_beg(kubex2::_db_svcport_curs, p, kubex2::_db) if (p.net == net) {
        if (ports) {
            lib_json::FNode &o = Obj(ports);
            Str(&o, "name", p.name);
            Num(&o, "port", p.port);
            if (slice) {
                Str(&o, "protocol", "TCP");
            }
        }
        n++;
    }ind_end;
    return n;
}

// The ctrl and ext Services, headless with no selector, and their EndpointSlices of the
// cluster file's addresses; and the PodDisruptionBudget.
static void RenderServices(kubex2::FCluster &cluster) {
    const char *nets[2] = {"ctrl", "ext"};
    for (int k = 0; k < 2; k++) {
        if (SvcPorts(NULL, nets[k], false) == 0) {
            continue;
        }
        tempstr name(tempstr() << cluster.name << "-" << nets[k]);
        lib_json::FNode *meta;
        lib_json::FNode &svc = Begin(cluster, "Service", name);
        meta = Meta(svc);
        lib_json::FNode &spec = Obj(&svc, "spec");
        Str(&spec, "clusterIP", "None");
        SvcPorts(&Ary(&spec, "ports"), nets[k], false);
        End(svc);
        lib_json::FNode &slice = Begin(cluster, "EndpointSlice", name);
        meta = Meta(slice);
        Str(lib_json::node_Find(meta, "labels"), "kubernetes.io/service-name", name);
        Str(&slice, "addressType", "IPv4");
        SvcPorts(&Ary(&slice, "ports"), nets[k], true);
        lib_json::FNode &eps = Ary(&slice, "endpoints");
        ind_beg(kubex2::_db_x2node_curs, node, kubex2::_db) {
            lib_json::FNode &e = Obj(&eps);
            Str(&Ary(&e, "addresses"), "", kubex2::HostAddr(node.host, nets[k]));
            Str(&e, "hostname", node.host);
        }ind_end;
        End(slice);
    }
    lib_json::FNode &pdb = Begin(cluster, "PodDisruptionBudget", cluster.name);
    lib_json::FNode &spec = Obj(&pdb, "spec");
    Num(&spec, "minAvailable", kubex2::x2node_N() > 0 ? kubex2::x2node_N() - 1 : 0);
    lib_json::FNode &ml = Obj(&Obj(&spec, "selector"), "matchLabels");
    Labels(ml, cluster);
    Str(&ml, "app.kubernetes.io/component", "node");
    End(pdb);
}

// -----------------------------------------------------------------------------

// The console container NAME in pod spec POD, x2ui serving the instance read-only on
// spec.console.port as the image's user, with the pod's securityContext.  Return the
// pod's volumes, to which the target adds instance.
static lib_json::FNode &ConsoleSpec(kubex2::FCluster &cluster, lib_json::FNode &pod, strptr name) {
    kubex2::Spec &spec = cluster.spec;
    vrfy(spec.image.ui != "", "kubex2.no_ui_image  comment:\"set spec.image.ui, or spec.console.enabled: false\"");
    lib_json::FNode &psc = Obj(&pod, "securityContext");
    Num(&psc, "runAsUser", 1000);
    Num(&psc, "runAsGroup", 1000);
    Num(&psc, "fsGroup", 1000);
    Flag(&psc, "runAsNonRoot", true);
    lib_json::FNode &c = Obj(&Ary(&pod, "containers"));
    Str(&c, "name", name);
    Str(&c, "image", spec.image.ui);
    Str(&c, "imagePullPolicy", spec.image.pullPolicy);
    lib_json::FNode &args = Ary(&c, "args");
    Str(&args, "", "bin/x2ui");
    Str(&args, "", "-initdir:/instance");
    Str(&args, "", tempstr() << "-port:" << spec.console.port);
    Unprivileged(c);
    lib_json::FNode &p = Obj(&Ary(&c, "ports"));
    Str(&p, "name", "http");
    Num(&p, "containerPort", spec.console.port);
    lib_json::FNode &hg = Obj(&Obj(&c, "readinessProbe"), "httpGet");
    Str(&hg, "path", "/");
    Str(&hg, "port", "http");
    Mount(Ary(&c, "volumeMounts"), "instance", "/instance", true);
    return Ary(&pod, "volumes");
}

// The x2ui console: Deployment, Service and NetworkPolicy.
static void RenderConsole(kubex2::FCluster &cluster) {
    kubex2::Spec &spec = cluster.spec;
    tempstr name(tempstr() << cluster.name << "-console");
    lib_json::FNode &dep = Begin(cluster, "Deployment", name);
    lib_json::FNode &ds = Obj(&dep, "spec");
    Num(&ds, "replicas", 1);
    lib_json::FNode &ml = Obj(&Obj(&ds, "selector"), "matchLabels");
    Labels(ml, cluster);
    Str(&ml, "app.kubernetes.io/component", "console");
    lib_json::FNode &tmpl = Obj(&ds, "template");
    lib_json::FNode &tl = Obj(&Obj(&tmpl, "metadata"), "labels");
    Labels(tl, cluster);
    Str(&tl, "app.kubernetes.io/component", "console");
    lib_json::FNode &pod = Obj(&tmpl, "spec");
    lib_json::FNode &vols = ConsoleSpec(cluster, pod, "x2ui");
    lib_json::FNode &seed = Obj(&Ary(&pod, "initContainers"));
    Str(&seed, "name", "seed");
    Str(&seed, "image", spec.image.ui);
    Str(&seed, "imagePullPolicy", spec.image.pullPolicy);
    lib_json::FNode &cmd = Ary(&seed, "command");
    Str(&cmd, "", "/bin/bash");
    Str(&cmd, "", "-ec");
    Str(&cmd, "", "tar -xzf /genesis/instance.tgz -C /instance --no-overwrite-dir");
    Unprivileged(seed);
    lib_json::FNode &sm = Ary(&seed, "volumeMounts");
    Mount(sm, "instance", "/instance");
    Mount(sm, "genesis", "/genesis", true);
    lib_json::FNode &iv = Obj(&vols);
    Str(&iv, "name", "instance");
    Obj(&iv, "emptyDir");
    lib_json::FNode &gv = Obj(&vols);
    Str(&gv, "name", "genesis");
    Str(&Obj(&gv, "secret"), "secretName", tempstr() << cluster.name << "-genesis-ui");
    End(dep);

    lib_json::FNode &svc = Begin(cluster, "Service", name);
    lib_json::FNode &ss = Obj(&svc, "spec");
    lib_json::FNode &sl = Obj(&ss, "selector");
    Labels(sl, cluster);
    Str(&sl, "app.kubernetes.io/component", "console");
    lib_json::FNode &sp = Obj(&Ary(&ss, "ports"));
    Str(&sp, "name", "http");
    Num(&sp, "port", spec.console.port);
    Str(&sp, "targetPort", "http");
    End(svc);

    lib_json::FNode &np = Begin(cluster, "NetworkPolicy", name);
    lib_json::FNode &ns = Obj(&np, "spec");
    lib_json::FNode &pl = Obj(&Obj(&ns, "podSelector"), "matchLabels");
    Labels(pl, cluster);
    Str(&pl, "app.kubernetes.io/component", "console");
    Str(&Ary(&ns, "policyTypes"), "", "Ingress");
    lib_json::FNode &in = Obj(&Ary(&ns, "ingress"));
    Obj(&Obj(&Ary(&in, "from")), "podSelector");
    Num(&Obj(&Ary(&in, "ports")), "port", spec.console.port);
    End(np);
}

// -----------------------------------------------------------------------------

// Render every object of the cluster from its spec and the loaded plan into FObj rows,
// replacing the last visit's.  Throws on a spec the objects cannot be made from.
void kubex2::Render(kubex2::FCluster &cluster) {
    ClearObj();
    vrfy(x2node_N() > 0, "kubex2.no_nodes  comment:\"the plan has no x2 node\"");
    for (u32 i = 0; i < u32(x2node_N()); i++) {
        kubex2::FX2node *node = NodeFind(i);
        vrfy(node, tempstr() << "kubex2.node_gap" << Keyval("idx", i));
        RenderNode(cluster, *node);
    }
    RenderServices(cluster);
    if (cluster.spec.console.enabled) {
        RenderConsole(cluster);
    }
}

// -----------------------------------------------------------------------------

// A static pod NAME on the host network: apiVersion, kind, metadata.name; return its spec.
static lib_json::FNode &BeginStatic(lib_json::FNode &root, strptr name) {
    Str(&root, "apiVersion", "v1");
    Str(&root, "kind", "Pod");
    Str(&Obj(&root, "metadata"), "name", name);
    lib_json::FNode &pod = Obj(&root, "spec");
    Flag(&pod, "hostNetwork", true);
    return pod;
}

// The static pod x2-<topo> of node NODE: NodeSpec's pod with hostPath storage, asking the
// node's own pages (HugeAsk), which x2tune reserved in the host's pool.  The kubelet admits
// the pod only when the pool it started with holds them, so a host pool POOLKB (kB, 0: not
// known) short of them is refused here, naming x2tune.  With TLS, volume tls is the host's
// copy of tls.yml's files of the host, which the deploy puts in the instance directory.
static void StaticNode(kubex2::FCluster &cluster, kubex2::FX2node &node, u64 poolkb, lib_json::FNode &root) {
    u64 needkb = HugePages(node) * 2048;
    vrfy(poolkb == 0 || poolkb >= needkb, tempstr() << "kubex2.pool_short" << Keyval("x2node", node.x2node)
         << Keyval("poolkb", poolkb) << Keyval("needkb", needkb)
         << Keyval("comment", "the host's huge-page pool holds fewer pages than the node maps; run the node's x2tune pod (-staticpod:tune) first"));
    tempstr name(tempstr() << "x2-" << kubex2::TopoName());
    lib_json::FNode &pod = BeginStatic(root, name);
    lib_json::FNode &vols = NodeSpec(cluster, node, pod, name);
    HostPathVolumes(cluster, node.host, vols);
    if (kubex2::TlsQ(cluster)) {
        lib_json::FNode &tv = Obj(&vols);
        Str(&tv, "name", "tls");
        lib_json::FNode &hp = Obj(&tv, "hostPath");
        Str(&hp, "path", tempstr() << HostDir(cluster) << "/tls");
        Str(&hp, "type", "Directory");
    }
}

// Volume NAME, the host's PATH, into VOLS.
static void HostPathVolume(lib_json::FNode &vols, strptr name, strptr path) {
    lib_json::FNode &v = Obj(&vols);
    Str(&v, "name", name);
    Str(&Obj(&v, "hostPath"), "path", path);
}

// The static pod x2tune of node NODE, run once before the node's: x2tune sizes the host's
// huge-page pool, states the TSC rate in the host's /etc/x2.d and tunes its interfaces for
// the node, from the rows the deploy wrote as /instance/x2tune.ssim.  It writes the host's
// /proc and /sys and reads the kernel log, so it runs privileged.
static void StaticTune(kubex2::FCluster &cluster, kubex2::FX2node &node, lib_json::FNode &root) {
    kubex2::Spec &spec = cluster.spec;
    vrfy(spec.image.server != "", "kubex2.no_image  comment:\"set -image\"");
    lib_json::FNode &pod = BeginStatic(root, "x2tune");
    Str(&pod, "restartPolicy", "Never");
    lib_json::FNode &c = Obj(&Ary(&pod, "containers"));
    Str(&c, "name", "x2tune");
    Str(&c, "image", spec.image.server);
    Str(&c, "imagePullPolicy", spec.image.pullPolicy);
    lib_json::FNode &args = Ary(&c, "args");
    Str(&args, "", "bin/x2tune");
    Str(&args, "", "-in:/instance/x2tune.ssim");
    Str(&args, "", tempstr() << "-x2node:" << node.x2node);
    lib_json::FNode &sc = Obj(&c, "securityContext");
    Num(&sc, "runAsUser", 0);
    Flag(&sc, "privileged", true);
    lib_json::FNode &mounts = Ary(&c, "volumeMounts");
    Mount(mounts, "huge", "/mnt/huge");
    Mount(mounts, "x2d", "/etc/x2.d");
    Mount(mounts, "instance", "/instance", true);
    lib_json::FNode &vols = Ary(&pod, "volumes");
    HostPathVolume(vols, "huge", "/mnt/huge");
    HostPathVolume(vols, "x2d", spec.node.x2dHostPath);
    HostPathVolume(vols, "instance", HostDir(cluster));
}

// The static pod x2ui-<topo>: ConsoleSpec's pod with the host's instance directory.
static void StaticConsole(kubex2::FCluster &cluster, lib_json::FNode &root) {
    tempstr name(tempstr() << "x2ui-" << kubex2::TopoName());
    lib_json::FNode &pod = BeginStatic(root, name);
    lib_json::FNode &v = Obj(&ConsoleSpec(cluster, pod, name));
    Str(&v, "name", "instance");
    lib_json::FNode &hp = Obj(&v, "hostPath");
    Str(&hp, "path", HostDir(cluster));
    Str(&hp, "type", "Directory");
}

// The static pod WHAT (node, tune or console) of host HOST of the loaded plan, as the
// kubelet of the ssh target runs it from /etc/kubernetes/manifests: the pods NodeSpec and
// ConsoleSpec make, as the StatefulSet and the console Deployment hold them, with the
// host's own storage and network.  POOLKB goes to the node's pod (StaticNode).
// Return the pod as YAML; throw on an unknown WHAT, or a node pod of a host with no node.
tempstr kubex2::StaticPod(kubex2::FCluster &cluster, strptr what, strptr host, u64 poolkb) {
    vrfy(what == "node" || what == "tune" || what == "console", tempstr() << "kubex2.bad_staticpod" << Keyval("staticpod", what)
         << Keyval("comment", "name node, tune or console"));
    kubex2::FX2node *node = NodeOfHost(host);
    vrfy(node || what == "console", tempstr() << "kubex2.no_node" << Keyval("host", host)
         << Keyval("comment", "the cluster file places no node on this host"));
    lib_json::FNode &root = Obj(NULL);
    if (what == "node") {
        StaticNode(cluster, *node, poolkb, root);
    } else if (what == "tune") {
        StaticTune(cluster, *node, root);
    } else {
        StaticConsole(cluster, root);
    }
    tempstr ret;
    PrintYaml(root, ret);
    lib_json::node_Delete(root);
    return ret;
}
