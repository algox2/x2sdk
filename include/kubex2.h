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
// Header: include/kubex2.h
//

#include "include/gen/kubex2_gen.h"
#include "include/gen/kubex2_gen.inl.h"

namespace kubex2 { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/kubex2/crd.cpp
    //

    // The JSON key of field FIELD (a dmmeta.field key): its name, less the trailing _ that
    // keeps a C++ keyword from naming a member (kubex2.Eni.int_ is key int).
    tempstr JsonKey(strptr field);

    // The Json cfmt of kubex2.Eni and kubex2.Subnet is Extern only for the JSON key int: these
    // are the reads and prints amc would write, with key int for field int_.
    //     (user-implemented function, prototype is in amc-generated header)
    // bool Eni_ReadJsonMaybe(kubex2::Eni &row, lib_json::FNode &node); // dmmeta.cfmt:kubex2.Eni.Json
    // lib_json::FNode *Eni_FmtJson(kubex2::Eni &row, lib_json::FNode *parent); // dmmeta.cfmt:kubex2.Eni.Json
    // bool Subnet_ReadJsonMaybe(kubex2::Subnet &row, lib_json::FNode &node); // dmmeta.cfmt:kubex2.Subnet.Json
    // lib_json::FNode *Subnet_FmtJson(kubex2::Subnet &row, lib_json::FNode *parent); // dmmeta.cfmt:kubex2.Subnet.Json

    // The MAC of host ENI's ENI on x2 network NET; empty when it has none.
    strptr EniMac(kubex2::Eni &eni, strptr net);

    // The cidr of x2 network NET in zone SUBNET; empty when it lists none.
    strptr ZoneCidr(kubex2::Subnet &subnet, strptr net);

    // The schema of ctype CTYPE under NODE: type object, a property per field in field order.
    void Schema(lib_json::FNode &node, strptr ctype);

    // The CRD as a JSON tree.
    lib_json::FNode &Crd();
    void YamlValue(lib_json::FNode &node, int indent, cstring &out);

    // Print ROOT as one YAML document.
    void PrintYaml(lib_json::FNode &root, cstring &out);

    // -------------------------------------------------------------------
    // cpp/kubex2/kube.cpp
    //

    // Return the API path of the objects of KIND in namespace NS: /api/v1/... for the core
    // group, /apis/<group>/<version>/... for the others, with /<name> when NAME is set.
    // An empty NS is every namespace.
    tempstr KindPath(kubex2::FKind &kind, strptr ns, strptr name);

    // Call the API: METHOD on PATH with BODY of content type CTYPE.  Return the HTTP status,
    // or 0 when the exchange failed, with the reply (or the transport error) in OUT.
    int KubeCall(strptr method, strptr path, strptr body, strptr ctype, cstring &out);

    // GET PATH and parse the reply into PARSER.  Return the HTTP status; a 2xx reply that
    // does not parse throws.
    int KubeGet(strptr path, lib_json::FParser &parser);

    // Annotation or label KEY of the object NODE, empty when absent.  A key holds dots and
    // slashes, so this walks the map by hand.
    strptr MetaGet(lib_json::FNode *node, strptr map, strptr key);

    // Record object NODE of KIND as an FLive row: its uid, x2 node label, deletion and hash
    // annotation, and by kind the pod's revision, readiness, Node and why it does not run
    // (PodWhy), the StatefulSet's update revision, the Secret's fsid and image, the replace
    // ConfigMap's token and claims.
    kubex2::FLive &LiveRecord(kubex2::FKind &kind, lib_json::FNode *node);

    // Read the objects of KIND labelled with the cluster's instance label into FLive rows.
    // A refused read throws: a step must never take an unread list for an empty one.
    void LiveList(kubex2::FCluster &cluster, strptr kindname, strptr extra_selector);

    // GET one object of KIND by NAME into an FLive row.  Return true when it exists, false
    // on 404; any other answer throws.
    bool LiveGet(kubex2::FCluster &cluster, strptr kindname, strptr name);

    // Server-side apply OBJ (field manager kubex2, forcing ownership of the fields it sets).
    // Return true on success; the refusal is the error text in ERR.
    bool Apply(kubex2::FCluster &cluster, kubex2::FObj &obj, cstring &err);

    // Server-side apply BODY onto object OBJ as field manager MANAGER; FORCE takes the fields
    // another manager owns, else the server refuses them with 409.  Return the HTTP status;
    // a refusal sets ERR to the object, the status and the server's message.
    int ApplyAs(kubex2::FCluster &cluster, kubex2::FObj &obj, strptr body, strptr manager, bool force, cstring &err);

    // Create object NAME of core KIND (Secret, ConfigMap) of the cluster from DATA, a JSON
    // object of key to value (base64 for a Secret), labelled with the instance and COMPONENT
    // and annotated with ANNOT (JSON object, may be NULL).  A Secret is type Opaque.  Return
    // the HTTP status: 201, or 409 when it exists.  The body is never logged: it holds tokens.
    int CreateData(kubex2::FCluster &cluster, strptr kindname, strptr name, strptr component, lib_json::FNode &data, lib_json::FNode *annot);

    // Create Secret NAME of the cluster (CreateData).
    int CreateSecret(kubex2::FCluster &cluster, strptr name, strptr component, lib_json::FNode &data, lib_json::FNode *annot);

    // The DATA key KEY of Secret NAME, decoded, into OUT.  Return true when the Secret and the
    // key exist.
    bool SecretGet(kubex2::FCluster &cluster, strptr name, strptr key, cstring &out);

    // Delete object NAME of KIND of the cluster.  Return the HTTP status: 200 or 202, or 404
    // when it is gone.
    int DeleteObj(kubex2::FCluster &cluster, strptr kindname, strptr name);

    // Record Kubernetes Event TYPE (Normal, Warning) with REASON and MESSAGE on the cluster's
    // X2Cluster, as component kubex2.  Return the HTTP status (201); a failure is logged as
    // kubex2.event_failed, and the act it records stands.
    int PostEvent(kubex2::FCluster &cluster, strptr type, strptr reason, strptr message);

    // Write STATUS as the cluster's status (merge patch of the status subresource).
    int PatchStatus(kubex2::FCluster &cluster, kubex2::Status &status);

    // Forget the objects read and rendered for the last cluster visited.
    void ClearLive();
    void ClearObj();

    // -------------------------------------------------------------------
    // cpp/kubex2/kubex2.cpp
    //

    // One pass: list the X2Clusters (of -ns, or of every namespace), drop the rows of the ones
    // gone, and visit each.  A failed list skips the pass.
    //     (user-implemented function, prototype is in amc-generated header)
    // void resync_Step(); // dmmeta.fstep:kubex2.FDb.resync
    // void Main(); // dmmeta.main:kubex2

    // -------------------------------------------------------------------
    // cpp/kubex2/override.cpp
    //

    // kubex2.Rawjson keeps any JSON value as its text: kubex2 reads none of an override's object.
    //     (user-implemented function, prototype is in amc-generated header)
    // bool Rawjson_ReadJsonMaybe(kubex2::Rawjson &row, lib_json::FNode &node); // dmmeta.cfmt:kubex2.Rawjson.Json
    // lib_json::FNode *Rawjson_FmtJson(kubex2::Rawjson &row, lib_json::FNode *parent); // dmmeta.cfmt:kubex2.Rawjson.Json

    // The id of override target TARGET in names: node/0 is node-0.  Field manager
    // kubex2-overrides-<id> applies the override, and annotation x2.algox2.com/override-<id>
    // holds the hash of what it applied.
    tempstr TargetId(strptr target);

    // Check spec.overrides: each target known and listed once, each object a JSON object.
    // Return the problems, empty when there are none; kubex2 applies no override in error.
    tempstr OverrideCheck(kubex2::FCluster &cluster);

    // The override of TARGET, NULL when spec.overrides has none (or OverrideCheck refuses it).
    kubex2::Override *OverrideFind(kubex2::FCluster &cluster, strptr target);

    // The targets whose overrides apply to OBJ, separated by spaces: all, then the object's
    // own (node and node/<i> for a node's StatefulSet, console, service/<role>).
    tempstr Targets(kubex2::FCluster &cluster, kubex2::FObj &obj);

    // The body that applies override OVR onto OBJ: the override's object with OBJ's
    // apiVersion, kind, name and namespace, and annotation x2.algox2.com/override-<id> set to
    // its hash, which HASH receives.  kubex2 merges nothing else: the server does.
    tempstr OverrideBody(kubex2::FCluster &cluster, kubex2::FObj &obj, kubex2::Override &ovr, cstring &hash);

    // Override: for each rendered object and each target that covers it, apply the target's
    // override when its hash moved, as manager kubex2-overrides-<id> without force, so a field
    // kubex2 owns is refused (409) and nothing changes; and when the target has no override
    // but the object carries one it applied, apply the empty body so its fields go.  A
    // refusal sets the condition and leaves that object as it was; the visit goes on.  A
    // node's StatefulSet whose template changes rolls in step Roll as any other change.
    //     (user-implemented function, prototype is in amc-generated header)
    // void step_Override_decide(kubex2::FStep &step); // kubex2db.step:Override

    // -------------------------------------------------------------------
    // cpp/kubex2/plan.cpp
    //

    // Digest of TEXT as 16 hex digits (FNV-1a 64).
    tempstr Digest(strptr text);

    // The cluster's work directory under -workdir: <ns>.<name>.
    tempstr WorkDir(kubex2::FCluster &cluster);

    // Run x2topo on the cluster's spec.cluster when its digest changed: -check -printssim
    // keeps the topology's rows (cluster.plan), -check -printssim -f:json the same rows as JSON
    // (cluster.planrows), then -printcfg -hosts -all -f:json the cluster file with its machines
    // (cluster.planjson).  When any run refuses, all three stay empty and cluster.planerr holds
    // what x2topo said.
    void Plan(kubex2::FCluster &cluster);

    // Load the cluster's plan into kubex2's tables, replacing the last visit's: the topology's
    // rows (topo, x2node, gwport) from the JSON rows of cluster.planrows and the machines from
    // cluster.planjson.  Give each x2node its index and its host.  Throw when a row or the JSON
    // is not the shape kubex2 reads.
    void LoadView(kubex2::FCluster &cluster);

    // The topology's name, the cluster file's name:.
    strptr TopoName();

    // Node IDX of the plan, in node order; NULL past the last.
    kubex2::FX2node *NodeFind(u32 idx);

    // The node of the plan on host HOST; NULL when none.
    kubex2::FX2node *NodeOfHost(strptr host);

    // The address of HOST on network NET (ctrl, int or ext); empty when the host has none.
    strptr HostAddr(strptr host, strptr net);

    // The cidr of network NET.
    strptr NetCidr(strptr net);

    // -------------------------------------------------------------------
    // cpp/kubex2/render.cpp
    //

    // The node serves TLS: spec.node.tlsconf names instance or instanceanon, the x2db.tlsconf rows
    // whose files are /instance/tls.  Then every dial that carries root's token (x2cli, x2diag,
    // the join's x2read) goes to a gateway's x2s-ctrl port over TLS.  Throws on another value.
    bool TlsQ(kubex2::FCluster &cluster);

    // The subnet of NET for a node in ZONE: the zone's entry of spec.network.subnets when the
    // list is not empty (every zone must be listed, with every network), else the network's cidr.
    tempstr ZoneSubnet(kubex2::FCluster &cluster, strptr zone, strptr net);

    // The port of node 0's first x2-ctrl gateway, which the readiness probe and x2cli dial.
    i32 CtrlPort();

    // Render every object of the cluster from its spec and the loaded plan into FObj rows,
    // replacing the last visit's.  Throws on a spec the objects cannot be made from.
    void Render(kubex2::FCluster &cluster);

    // The static pod WHAT (node, tune or console) of host HOST of the loaded plan, as the
    // kubelet of the ssh target runs it from /etc/kubernetes/manifests: the pods NodeSpec and
    // ConsoleSpec make, as the StatefulSet and the console Deployment hold them, with the
    // host's own storage and network.  POOLKB goes to the node's pod (StaticNode).
    // Return the pod as YAML; throw on an unknown WHAT, or a node pod of a host with no node.
    tempstr StaticPod(kubex2::FCluster &cluster, strptr what, strptr host, u64 poolkb);

    // -------------------------------------------------------------------
    // cpp/kubex2/step.cpp
    //

    // Current time, RFC 3339 UTC.
    tempstr Now();

    // Set gateway GW's STATE (answers, silent, down) as this visit's x2diag judged it.  Its
    // since is the cluster's status's while the status holds the same state for it, else now.
    void GwSetState(kubex2::FCluster &cluster, kubex2::Gw &gw, strptr state);

    // Set condition TYPE of the status this visit writes.  lastTransitionTime moves only
    // when the status changes from what the cluster's status held.
    void SetCond(strptr type, bool status, strptr reason, strptr message);

    // The pod view of each node of the plan (FX2node pod, sts, ready, deleting, current, why) from
    // the objects this visit read.  The decisions of Gateways, Roll and Ready read only it,
    // x2state and the gw rows, so -health can make them from rows (LoadWorld).
    void NodeView(kubex2::FCluster &cluster);

    // Plan: x2topo plans spec.cluster (only when it changed), and the visit loads the rows.
    //     (user-implemented function, prototype is in amc-generated header)
    // void step_Plan_decide(kubex2::FStep &step); // kubex2db.step:Plan

    // Genesis: once.  Nothing when <cluster>-genesis exists.  Refuse when any other Secret it
    // writes exists without it, or (csi) a node's instance claim does: either is a cluster
    // kubex2 cannot see whole, and a second fsid would make a second, empty cluster.
    // void step_Genesis_decide(kubex2::FStep &step); // kubex2db.step:Genesis

    // Apply: render the cluster's objects and apply each whose hash the live object does not
    // carry, all in one act.  A refusal (an immutable field, a missing kind) blocks.
    // void step_Apply_decide(kubex2::FStep &step); // kubex2db.step:Apply

    // Gateways: the cluster's view of its gateways, as this visit's x2diag judged them.
    // Condition Gateways is True, Answer, when every gateway answers; False, Silent, naming each
    // silent one, when any is; else False, Down (a node down).  kubex2 restarts nothing for a
    // silent gateway: it reports it, and step Roll holds a roll on it.  A pure function of the
    // gw rows, into the condition.
    void GatewaysPlan(strptr cond);

    // Judge every gateway (Gwdiag, one x2diag child), then decide (GatewaysPlan).
    //     (user-implemented function, prototype is in amc-generated header)
    // void step_Gateways_decide(kubex2::FStep &step); // kubex2db.step:Gateways

    // The name of node IDX's replace ConfigMap: it exists while step Replace replaces the node,
    // and the node pod's join init container reads it (render.cpp).
    tempstr ReplaceName(kubex2::FCluster &cluster, u32 idx);

    // Replace: bring node N back with empty drives once per new token of spec.replace, one node
    // at a time.  A replace runs as acts over visits, each decided from the replace view:
    // mark    write ConfigMap <cluster>-replace-n<N> with the token, the other nodes' gateways
    // and the node's claims (name=uid); only with three nodes or more, csi storage and
    // every other node up, else condition Replaced False, reason Refused, and no act
    // wipe    while a claim the ConfigMap names exists and is not being deleted, or the pod
    // holding it still runs: delete those claims and the pod
    // restart the StatefulSet made the pod again before the old claims were gone, so it has no
    // instance claim: delete the pod, and the StatefulSet makes the claims anew
    // done    the new pod is Ready and x2 records the node up: the status records the token
    // unmark  a ConfigMap whose token the status records, or that no token of spec.replace names
    // The new pod's join init container saves /sys/cmd as x2fs/sys/cmd.join before its x2sup
    // starts (render.cpp).  A wait stops the visit too: the node is down until it rejoins.
    // A pure function of the node view and the replace view, into _db.act and the condition.
    void ReplacePlan(kubex2::FCluster &cluster, strptr cond);

    // The acts of a replace in progress on NODE (ReplacePlan's wipe, restart, done and wait).
    void ReplaceBusyPlan(kubex2::FCluster &cluster, kubex2::FX2node &node, strptr cond);

    // Read the replace view, decide (ReplacePlan), make the act it decided, and record each act
    // but a wait as a Kubernetes Event on the X2Cluster.
    //     (user-implemented function, prototype is in amc-generated header)
    // void step_Replace_decide(kubex2::FStep &step); // kubex2db.step:Replace

    // Roll: a node pod that does not run its StatefulSet's latest template (a new
    // spec.image.server included) is restarted, one at a time, lowest index
    // first, and only when every other node is well: its pod Ready, x2 records it up, and
    // each of its gateways answers.  When one node is unwell and it is a stale one, that one
    // is restarted first: a restart is what fixes a template that broke it, or a silent
    // gateway, and takes nothing more away.  Any other unwell node holds the roll.
    // A pure function of the node view and the gw rows, into _db.act and the condition.
    void RollPlan(kubex2::FCluster &cluster, strptr cond);

    // Decide (RollPlan) and delete the pod it restarts: the node's stop request: x2sup hands
    // its partitions to a peer and exits; the StatefulSet makes the pod again from the latest
    // template.
    //     (user-implemented function, prototype is in amc-generated header)
    // void step_Roll_decide(kubex2::FStep &step); // kubex2db.step:Roll

    // Oidc: the issuers of spec.oidc against the ones x2 holds (FDb.x2out).  COND is True,
    // Kept when x2 holds every one, else False, Missing, naming the ones to create and the
    // ones kept.  Decides only: step Oidc creates them.
    void OidcPlan(kubex2::FCluster &cluster, strptr cond);

    // Oidc: once every node is up, read x2's issuers and users (ListX2) and create each issuer
    // of spec.oidc that x2 lacks; an issuer x2 holds is kept as it is.
    //     (user-implemented function, prototype is in amc-generated header)
    // void step_Oidc_decide(kubex2::FStep &step); // kubex2db.step:Oidc

    // Users: make the first missing user of spec.users (UserMissingQ), once every node is up.
    // A Secret that exists is kept: nothing is minted again.
    // void step_Users_decide(kubex2::FStep &step); // kubex2db.step:Users

    // Ready: every node pod Ready, x2 records every node up, and every gateway answers.
    void ReadyPlan(kubex2::FCluster &cluster, strptr cond);
    //     (user-implemented function, prototype is in amc-generated header)
    // void step_Ready_decide(kubex2::FStep &step); // kubex2db.step:Ready

    // The cluster's phase, from the conditions: Blocked when a step refused, Genesis while the
    // genesis was made, Rolling during a roll, Replacing during a replace, Ready when Ready,
    // Degraded when a gateway is silent (over Starting and Rolling: a silent gateway holds a
    // roll), else Pending before a plan and Starting after it.
    tempstr Phase();

    // Visit CLUSTER: read its view, run the steps in rank order until one stops the visit,
    // carry the conditions of the steps that did not run from the last status, and write the
    // status when it changed.
    void Visit(kubex2::FCluster &cluster);

    // -------------------------------------------------------------------
    // cpp/kubex2/x2cli.cpp
    //

    // Make the cluster's identity, once: x2fs -create mints
    // the fsid, the fabric cookie and the first tokens; kubex2 writes each token as Secret
    // <cluster>-token-<user>, the instance without tokens as <cluster>-genesis-ui, and the
    // instance as <cluster>-genesis last, annotated with the fsid and the image: its presence
    // says the rest is there.  The caller (step Genesis) has checked that none of them, and no
    // node's instance claim, exists.  Throws when a tool or a write fails; a Secret written
    // before the failure makes the next visit refuse, as a half-written genesis must be.
    void Genesis(kubex2::FCluster &cluster);

    // Read the rows x2diag gateway printed (TEXT) into the visit: each report.x2diag_node row
    // sets its node's x2state and each report.x2diag_gw row its gateway's state (GwSetState); the
    // report.x2diag_gwhealth row ends a complete run.  A gateway with no row is down, as when
    // x2diag read no topology.  The first answering gateway in plan row order is _db.x2via, which
    // steps Oidc and Users send their commands to, and _db.x2seen says one answered.  Lines of other
    // types (findings, the verdict) pass.  Throws when a row names a node or gateway the plan
    // lacks, or when TEXT holds no report.x2diag_gwhealth row.
    void ReadGwdiag(kubex2::FCluster &cluster, strptr text);

    // Judge every gateway of the cluster with one x2diag gateway child (the gateway diagnostic,
    // txt/exe/x2diag/README.md#the-gateway-diagnostic) and read its rows (ReadGwdiag).  x2diag
    // asks each gateway node -ssim through that gateway alone, one after another, each bounded by
    // kProbeSec, with the console's instance and root's token in its environment (Env), over
    // TLS when the cluster serves TLS (ClientTlsconf), and
    // judges a gateway silent when it does not answer while x2 records its node up: the defect
    // (seen on EKS: cmd_stall after a pod restart) only a command to that gateway shows.  The
    // child as a whole gets kProbeSec for each gateway and each of its three config reads, and
    // 10 s more.  Before kubex2 holds the genesis Secrets no x2diag runs and every gateway is
    // down.  Throws when x2diag exits other than 0 (healthy) or 1 (not), or ReadGwdiag throws.
    void Gwdiag(kubex2::FCluster &cluster);

    // Put x2's issuers and users (x2cli oidc and user, as root, -ssim) in FDb.x2out, which
    // steps Oidc and Users read with X2HoldsQ.  Throws when x2cli fails.
    void ListX2(kubex2::FCluster &cluster);

    // Whether FDb.x2out holds a row of type HEAD (x2db.oidc, x2rest.User) whose attribute
    // ATTR is NAME.
    bool X2HoldsQ(strptr head, strptr attr, strptr name);

    // Create issuer OIDC of spec.oidc in x2, as root.  Throws when x2cli fails.
    void CreateOidc(kubex2::FCluster &cluster, kubex2::Oidc &oidc);

    // Make user USER of spec.users, which the caller found missing: create it in x2 when
    // missing there (CreateUser); a user with no issuer then gets a token with the entry's
    // perm and ttl in Secret <cluster>-user-<name>, which does not exist yet.  A user of an
    // issuer logs in with the issuer's JWT and gets no token.
    void MakeUser(kubex2::FCluster &cluster, kubex2::User &user);
}
