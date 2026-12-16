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
// Source: cpp/kubex2/step.cpp
//
// The steps.  A visit of one X2Cluster reads the view (its genesis Secret, its node
// StatefulSets and pods), then runs the kubex2db.step rows in rank order.  Each step decides
// from the view and either passes, writing its condition True, or acts once or blocks,
// writing its condition and setting _db.stop, which ends the visit: one act per cluster
// per pass, and every step level-triggered, so a restarted kubex2 decides again from what is.

#include "include/algo.h"
#include "include/kubex2.h"

// -----------------------------------------------------------------------------

// Current time, RFC 3339 UTC.
tempstr kubex2::Now() {
    time_t t = time(NULL);
    struct tm tm;
    gmtime_r(&t, &tm);
    char buf[32];
    strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm);
    return tempstr() << buf;
}

// Set gateway GW's STATE (answers, silent, down) as this visit's x2diag judged it.  Its
// since is the cluster's status's while the status holds the same state for it, else now.
void kubex2::GwSetState(kubex2::FCluster &cluster, kubex2::Gw &gw, strptr state) {
    gw.state = state;
    gw.since = Now();
    ind_beg(kubex2::Status_nodes_curs, ns, cluster.status) if (ns.index == gw.idx) {
        ind_beg(kubex2::Nodestat_gateways_curs, old, ns) if (old.gw == gw.gw && old.state == state && old.since != "") {
            gw.since = old.since;
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Set condition TYPE of the status this visit writes.  lastTransitionTime moves only
// when the status changes from what the cluster's status held.
void kubex2::SetCond(strptr type, bool status, strptr reason, strptr message) {
    kubex2::Cond *cond = NULL;
    ind_beg(kubex2::Status_conditions_curs, c, _db.status) if (c.type == type) {
        cond = &c;
    }ind_end;
    if (!cond) {
        cond = &conditions_Alloc(_db.status);
        cond->type = type;
    }
    cond->status = status ? "True" : "False";
    cond->reason = reason;
    cond->message = message;
    cond->lastTransitionTime = Now();
    ind_beg(kubex2::Status_conditions_curs, old, _db.c_cluster->status) if (old.type == type && old.status == cond->status) {
        cond->lastTransitionTime = old.lastTransitionTime;
    }ind_end;
}

// Act or block: set the condition and end the visit.
static void Stop(strptr type, bool status, strptr reason, strptr message) {
    kubex2::SetCond(type, status, reason, message);
    kubex2::_db.stop = true;
}

// -----------------------------------------------------------------------------

static tempstr PodName(kubex2::FCluster &cluster, u32 idx) {
    return tempstr() << cluster.name << "-n" << idx << "-0";
}
static kubex2::FLive *Pod(kubex2::FCluster &cluster, u32 idx) {
    return kubex2::ind_live_Find(tempstr() << "Pod/" << PodName(cluster, idx));
}
static kubex2::FLive *Sts(kubex2::FCluster &cluster, u32 idx) {
    return kubex2::ind_live_Find(tempstr() << "StatefulSet/" << cluster.name << "-n" << idx);
}
// The pod view of each node of the plan (FX2node pod, sts, ready, deleting, current, why) from
// the objects this visit read.  The decisions of Gateways, Roll and Ready read only it,
// x2state and the gw rows, so -health can make them from rows (LoadWorld).
void kubex2::NodeView(kubex2::FCluster &cluster) {
    ind_beg(_db_x2node_curs, node, _db) {
        kubex2::FLive *pod = Pod(cluster, node.idx);
        kubex2::FLive *sts = Sts(cluster, node.idx);
        node.pod = pod != NULL;
        node.ready = pod && pod->ready;
        node.deleting = pod && pod->deleting;
        node.sts = sts && sts->rev != "";
        node.current = pod && node.sts && pod->rev == sts->rev;
        node.why = pod ? strptr(pod->why) : strptr();
    }ind_end;
}

// The node's pod runs an older template than its StatefulSet's.
static bool StaleQ(kubex2::FX2node &node) {
    return node.pod && node.sts && !node.current;
}

// Why NODE is down: its pod does not exist, is not Ready or is stopping (with why the pod
// does not run, when the API says: a failed tune init container names x2tune's refusal),
// no gateway answered, or x2 records the node other than up.  Empty when it is up.
static tempstr DownWhy(kubex2::FCluster &cluster, kubex2::FX2node &node) {
    tempstr why;
    if (!node.pod || !node.ready || node.deleting) {
        why << "pod " << PodName(cluster, node.idx) << (node.pod ? (node.deleting ? " is stopping" : " is not Ready") : " does not exist");
        if (node.pod && node.why != "") {
            why << ": " << node.why;
        }
    } else if (!kubex2::_db.x2seen) {
        why << "no gateway answered node -ssim";
    } else if (node.x2state != "up") {
        why << "x2 records node-" << node.idx << " " << (node.x2state != "" ? strptr(node.x2state) : strptr("absent"));
    }
    return why;
}

// The first node other than SKIP that is down (DownWhy, into WHY); NULL when none.
static kubex2::FX2node *NotUp(kubex2::FCluster &cluster, tempstr &why, kubex2::FX2node *skip) {
    kubex2::FX2node *ret = NULL;
    ind_beg(kubex2::_db_x2node_curs, node, kubex2::_db) if (!ret && &node != skip) {
        tempstr w(DownWhy(cluster, node));
        if (w != "") {
            ret = &node;
            why = w;
        }
    }ind_end;
    return ret;
}

// The silent gateways of node IDX, or of every node when ALL, as "x2gw-<i>-<g> silent",
// joined by ", "; empty when none.  The time each went silent is in status.nodes[].gateways.
static tempstr SilentList(u32 idx, bool all) {
    tempstr ret;
    ind_beg(kubex2::_db_gw_curs, gw, kubex2::_db) if (gw.state == "silent" && (all || gw.idx == idx)) {
        ret << (ret != "" ? ", " : "") << gw.gw << " silent";
    }ind_end;
    return ret;
}

// Why NODE is unwell: down (DownWhy), or one of its gateways is silent.  Empty when well.
static tempstr UnwellWhy(kubex2::FCluster &cluster, kubex2::FX2node &node) {
    tempstr ret(DownWhy(cluster, node));
    if (ret == "") {
        tempstr silent(SilentList(node.idx, false));
        if (silent != "") {
            ret << "gateway " << silent;
        }
    }
    return ret;
}

// Record act ACT (restart, wait, block) on NODE in _db.act.
static kubex2::Act &PlanAct(strptr act, kubex2::FX2node *node, strptr reason, strptr message) {
    kubex2::Act &ret = kubex2::act_Alloc();
    ret.act = act;
    ret.host = node ? strptr(node->host) : strptr();
    ret.reason = reason;
    ret.message = message;
    return ret;
}

// -----------------------------------------------------------------------------

// Plan: x2topo plans spec.cluster (only when it changed), and the visit loads the rows.
void kubex2::step_Plan_decide(kubex2::FStep &step) {
    kubex2::FCluster &cluster = *_db.c_cluster;
    Plan(cluster);
    if (cluster.planerr != "") {
        Stop(step.cond, false, "PlanRefused", cluster.planerr);
    } else {
        LoadView(cluster);
        NodeView(cluster);
        SetCond(step.cond, true, "Planned", tempstr() << "topology " << TopoName() << ", " << x2node_N() << " nodes");
    }
}

// -----------------------------------------------------------------------------

// Genesis: once.  Nothing when <cluster>-genesis exists.  Refuse when any other Secret it
// writes exists without it, or (csi) a node's instance claim does: either is a cluster
// kubex2 cannot see whole, and a second fsid would make a second, empty cluster.
void kubex2::step_Genesis_decide(kubex2::FStep &step) {
    kubex2::FCluster &cluster = *_db.c_cluster;
    kubex2::FLive *gen = ind_live_Find(tempstr() << "Secret/" << cluster.name << "-genesis");
    if (gen) {
        _db.status.fsid = gen->fsid;
        _db.status.image = gen->image;
        SetCond(step.cond, true, "Exists", tempstr() << "fsid " << gen->fsid);
        return;
    }
    const char *others[4] = {"-genesis-ui", "-token-root", "-token-ui", "-token-bench"};
    for (int i = 0; i < 4; i++) {
        tempstr name(tempstr() << cluster.name << others[i]);
        if (LiveGet(cluster, "Secret", name)) {
            Stop(step.cond, false, "HalfWritten", tempstr() << "Secret " << name << " exists and " << cluster.name
                 << "-genesis does not: a genesis that stopped half way; delete the cluster's genesis and token Secrets to make a new one");
            return;
        }
    }
    if (cluster.spec.storage.mode == "csi") {
        ind_beg(_db_x2node_curs, node, _db) if (!_db.stop) {
            tempstr claim(tempstr() << "instance-" << cluster.name << "-n" << node.idx << "-0");
            if (LiveGet(cluster, "PersistentVolumeClaim", claim)) {
                Stop(step.cond, false, "OrphanClaim", tempstr() << "claim " << claim << " holds a node's instance from an earlier genesis whose Secret "
                     << cluster.name << "-genesis is gone; restore that Secret, or delete the cluster's claims to start a new cluster");
            }
        }ind_end;
        if (_db.stop) {
            return;
        }
    }
    Genesis(cluster);
    LiveGet(cluster, "Secret", tempstr() << cluster.name << "-genesis");
    gen = ind_live_Find(tempstr() << "Secret/" << cluster.name << "-genesis");
    _db.status.fsid = gen ? strptr(gen->fsid) : strptr();
    _db.status.image = cluster.spec.image.server;
    Stop(step.cond, true, "Made", tempstr() << "fsid " << _db.status.fsid);
}

// -----------------------------------------------------------------------------

// Apply: render the cluster's objects and apply each whose hash the live object does not
// carry, all in one act.  A refusal (an immutable field, a missing kind) blocks.
void kubex2::step_Apply_decide(kubex2::FStep &step) {
    kubex2::FCluster &cluster = *_db.c_cluster;
    Render(cluster);
    ind_beg(_db_kind_curs, kind, _db) if (kind.apply && kind.kind != "StatefulSet") {
        LiveList(cluster, kind.kind, "");
    }ind_end;
    int napply = 0;
    cstring err;
    ind_beg(_db_zd_obj_curs, obj, _db) {
        kubex2::FLive *live = ind_live_Find(obj.obj);
        if (!live || live->hash != obj.hash) {
            cstring e;
            if (Apply(cluster, obj, e)) {
                napply++;
            } else if (err == "") {
                err = e;
            }
        }
    }ind_end;
    if (err != "") {
        Stop(step.cond, false, "ApplyFailed", err);
    } else if (napply > 0) {
        Stop(step.cond, true, "Applied", tempstr() << napply << " of " << zd_obj_N() << " objects applied");
    } else {
        SetCond(step.cond, true, "UpToDate", tempstr() << zd_obj_N() << " objects");
    }
}

// -----------------------------------------------------------------------------

// Gateways: the cluster's view of its gateways, as this visit's x2diag judged them.
// Condition Gateways is True, Answer, when every gateway answers; False, Silent, naming each
// silent one, when any is; else False, Down (a node down).  kubex2 restarts nothing for a
// silent gateway: it reports it, and step Roll holds a roll on it.  A pure function of the
// gw rows, into the condition.
void kubex2::GatewaysPlan(strptr cond) {
    int nanswer = 0, nsilent = 0;
    ind_beg(_db_gw_curs, gw, _db) {
        nanswer += gw.state == "answers";
        nsilent += gw.state == "silent";
    }ind_end;
    if (nsilent > 0) {
        SetCond(cond, false, "Silent", tempstr() << nsilent << " of " << gw_N() << " gateways do not answer node -ssim while x2 records their node up: "
                << SilentList(0, true));
    } else {
        bool all = nanswer == gw_N();
        SetCond(cond, all, all ? "Answer" : "Down", tempstr() << nanswer << " of " << gw_N() << " gateways answer"
                << (all ? "" : "; the others' nodes are down"));
    }
}

// Judge every gateway (Gwdiag, one x2diag child), then decide (GatewaysPlan).
void kubex2::step_Gateways_decide(kubex2::FStep &step) {
    kubex2::FCluster &cluster = *_db.c_cluster;
    Gwdiag(cluster);
    GatewaysPlan(step.cond);
}

// -----------------------------------------------------------------------------

// The name of node IDX's replace ConfigMap: it exists while step Replace replaces the node,
// and the node pod's join init container reads it (render.cpp).
tempstr kubex2::ReplaceName(kubex2::FCluster &cluster, u32 idx) {
    return tempstr() << cluster.name << "-replace-n" << idx;
}

// The name of node IDX's instance claim, which its StatefulSet's volumeClaimTemplates make.
static tempstr InstanceClaim(kubex2::FCluster &cluster, u32 idx) {
    return tempstr() << "instance-" << cluster.name << "-n" << idx << "-0";
}

// The replace view of each node of the plan (FX2node replaced, mark, oldclaim, oldclaimdel,
// claim): the token the status records, the node's replace ConfigMap, and whether the claims
// it names (name=uid) and the pod's instance claim exist.  ReplacePlan reads only it, so
// -health can make the decisions from rows (LoadWorld).
static void ReplaceView(kubex2::FCluster &cluster) {
    kubex2::LiveList(cluster, "ConfigMap", "%2Capp.kubernetes.io%2Fcomponent%3Dreplace");
    kubex2::LiveList(cluster, "PersistentVolumeClaim", "");
    ind_beg(kubex2::_db_x2node_curs, node, kubex2::_db) {
        ind_beg(kubex2::Status_nodes_curs, ns, cluster.status) if (ns.index == node.idx) {
            node.replaced = ns.replaced;
        }ind_end;
        kubex2::FLive *mark = kubex2::ind_live_Find(tempstr() << "ConfigMap/" << kubex2::ReplaceName(cluster, node.idx));
        node.mark = mark ? strptr(mark->token) : strptr();
        node.oldclaim = false;
        node.oldclaimdel = true;
        ind_beg(algo::Word_curs, pair, mark ? strptr(mark->claims) : strptr()) {
            kubex2::FLive *claim = kubex2::ind_live_Find(tempstr() << "PersistentVolumeClaim/" << Pathcomp(pair, "=LL"));
            if (claim && claim->uid == Pathcomp(pair, "=LR")) {
                node.oldclaim = true;
                node.oldclaimdel = node.oldclaimdel && claim->deleting;
            }
        }ind_end;
        node.claim = kubex2::ind_live_Find(tempstr() << "PersistentVolumeClaim/" << InstanceClaim(cluster, node.idx)) != NULL;
    }ind_end;
}

// The token spec.replace gives node IDX; empty when it names the node in no entry.
static strptr ReplaceToken(kubex2::FCluster &cluster, u32 idx) {
    strptr ret;
    ind_beg(kubex2::Spec_replace_curs, r, cluster.spec) if (r.node == idx) {
        ret = r.token;
    }ind_end;
    return ret;
}

// Why spec.replace cannot be read: an entry names a node the plan lacks, or a node twice.
// Empty when every entry is good.
static tempstr ReplaceBadWhy(kubex2::FCluster &cluster) {
    tempstr ret;
    ind_beg(kubex2::Spec_replace_curs, r, cluster.spec) if (ret == "") {
        int n = 0;
        ind_beg(kubex2::Spec_replace_curs, other, cluster.spec) {
            n += other.node == r.node;
        }ind_end;
        if (!kubex2::NodeFind(r.node)) {
            ret << "spec.replace names node " << r.node << ", which the cluster file does not have";
        } else if (n > 1) {
            ret << "spec.replace names node " << r.node << " " << n << " times";
        }
    }ind_end;
    return ret;
}

// Why node NODE, which a new token names, may not start its replace now: fewer than three
// nodes (an empty node rejoins only a surviving majority), hostPath storage (kubex2 cannot
// empty a host's directories), or another node down.  Empty when it may.
static tempstr ReplaceRefuseWhy(kubex2::FCluster &cluster, kubex2::FX2node &node) {
    tempstr ret;
    tempstr why;
    if (kubex2::x2node_N() < 3) {
        ret << "an empty node rejoins only a cluster of three nodes or more; this one has " << kubex2::x2node_N();
    } else if (cluster.spec.storage.mode != "csi") {
        ret << "spec.storage.mode " << cluster.spec.storage.mode << ": kubex2 empties a node's drives by deleting its claims, which only csi has";
    } else if (NotUp(cluster, why, &node)) {
        ret << "the other nodes must all be up: " << why;
    }
    return ret;
}

// Replace: bring node N back with empty drives once per new token of spec.replace, one node
// at a time.  A replace runs as acts over visits, each decided from the replace view:
//   mark    write ConfigMap <cluster>-replace-n<N> with the token, the other nodes' gateways
//           and the node's claims (name=uid); only with three nodes or more, csi storage and
//           every other node up, else condition Replaced False, reason Refused, and no act
//   wipe    while a claim the ConfigMap names exists and is not being deleted, or the pod
//           holding it still runs: delete those claims and the pod
//   restart the StatefulSet made the pod again before the old claims were gone, so it has no
//           instance claim: delete the pod, and the StatefulSet makes the claims anew
//   done    the new pod is Ready and x2 records the node up: the status records the token
//   unmark  a ConfigMap whose token the status records, or that no token of spec.replace names
// The new pod's join init container saves /sys/cmd as x2fs/sys/cmd.join before its x2sup
// starts (render.cpp).  A wait stops the visit too: the node is down until it rejoins.
// A pure function of the node view and the replace view, into _db.act and the condition.
void kubex2::ReplacePlan(kubex2::FCluster &cluster, strptr cond) {
    tempstr bad(ReplaceBadWhy(cluster));
    kubex2::FX2node *unmark = NULL, *busy = NULL, *next = NULL;
    ind_beg(_db_x2node_curs, node, _db) {
        strptr token = ReplaceToken(cluster, node.idx);
        bool pending = token != "" && token != node.replaced;
        if (node.mark != "" && (!pending || node.mark != token)) {
            unmark = unmark ? unmark : &node;
        } else if (node.mark != "") {
            busy = busy ? busy : &node;
        } else if (pending) {
            next = next ? next : &node;
        }
    }ind_end;
    if (bad != "") {
        SetCond(cond, false, "Refused", bad);
    } else if (unmark) {
        tempstr m(tempstr() << "node-" << unmark->idx << ": deleted ConfigMap " << ReplaceName(cluster, unmark->idx) << " of token " << unmark->mark);
        PlanAct("unmark", unmark, "Unmarked", m);
        Stop(cond, !busy && !next, "Unmarked", m);
    } else if (busy) {
        ReplaceBusyPlan(cluster, *busy, cond);
    } else if (next) {
        tempstr why(ReplaceRefuseWhy(cluster, *next));
        if (why != "") {
            SetCond(cond, false, "Refused", tempstr() << "node-" << next->idx << " not replaced: " << why);
        } else {
            tempstr m(tempstr() << "node-" << next->idx << ": replacing with empty drives (token " << ReplaceToken(cluster, next->idx) << ")");
            PlanAct("mark", next, "Replacing", m);
            Stop(cond, false, "Replacing", m);
        }
    } else {
        SetCond(cond, true, "Current", "no node to replace");
    }
}

// The acts of a replace in progress on NODE (ReplacePlan's wipe, restart, done and wait).
void kubex2::ReplaceBusyPlan(kubex2::FCluster &cluster, kubex2::FX2node &node, strptr cond) {
    tempstr pre(tempstr() << "node-" << node.idx << " (token " << node.mark << "): ");
    tempstr why(DownWhy(cluster, node));
    bool running = node.pod && !node.deleting;
    if (node.oldclaim && (!node.oldclaimdel || running)) {
        tempstr m(tempstr() << pre << "deleted its claims and its pod");
        PlanAct("wipe", &node, "Replacing", m);
        Stop(cond, false, "Replacing", m);
    } else if (node.oldclaim) {
        tempstr m(tempstr() << pre << "waiting for its old claims to go");
        PlanAct("wait", &node, "Replacing", m);
        Stop(cond, false, "Replacing", m);
    } else if (running && !node.claim) {
        tempstr m(tempstr() << pre << "restarted pod " << PodName(cluster, node.idx) << ", made before its claims");
        PlanAct("restart", &node, "Replacing", m);
        Stop(cond, false, "Replacing", m);
    } else if (why == "") {
        node.replaced = node.mark;
        tempstr m(tempstr() << "node-" << node.idx << " replaced (token " << node.mark << "): up with empty drives; its stores refill from their peers");
        PlanAct("done", &node, "Replaced", m);
        SetCond(cond, true, "Replaced", m);
    } else {
        tempstr m(tempstr() << pre << "rejoining: " << why);
        PlanAct("wait", &node, "Replacing", m);
        Stop(cond, false, "Replacing", m);
    }
}

// The other nodes' gateways, as x2read's -gw takes them: <ctrl address>:<port>, joined by ",".
static tempstr OtherGateways(kubex2::FX2node &node) {
    tempstr ret;
    ind_beg(kubex2::_db_gw_curs, gw, kubex2::_db) if (gw.idx != node.idx) {
        ret << (ret != "" ? "," : "") << gw.addr;
    }ind_end;
    return ret;
}

// Make replace act ACT on NODE: mark writes the ConfigMap, wipe deletes the claims it names
// and the pod, restart deletes the pod, unmark deletes the ConfigMap.  done and wait need no
// call: the visit writes the status.
static void ReplaceAct(kubex2::FCluster &cluster, kubex2::Act &act, kubex2::FX2node &node) {
    tempstr cm(kubex2::ReplaceName(cluster, node.idx));
    tempstr pod(PodName(cluster, node.idx));
    if (act.act == "mark") {
        tempstr token(ReplaceToken(cluster, node.idx));
        tempstr claims;
        ind_beg(kubex2::_db_zd_live_curs, live, kubex2::_db) if (StartsWithQ(live.live, "PersistentVolumeClaim/") && live.node == tempstr() << node.idx) {
            claims << (claims != "" ? " " : "") << ch_RestFrom(live.live, ch_N(strptr("PersistentVolumeClaim/"))) << "=" << live.uid;
        }ind_end;
        lib_json::FNode &data = lib_json::NewObjectNode(NULL);
        lib_json::NewStringNode(&data, "token", token);
        lib_json::NewStringNode(&data, "gw", OtherGateways(node));
        lib_json::FNode &annot = lib_json::NewObjectNode(NULL);
        lib_json::NewStringNode(&annot, "x2.algox2.com/token", token);
        lib_json::NewStringNode(&annot, "x2.algox2.com/claims", claims);
        int code = kubex2::CreateData(cluster, "ConfigMap", cm, "replace", data, &annot);
        lib_json::node_Delete(data);
        lib_json::node_Delete(annot);
        vrfy(code == 201, tempstr() << "kubex2.create_failed" << Keyval("configmap", cm) << Keyval("code", code));
    } else if (act.act == "wipe") {
        kubex2::FLive *mark = kubex2::ind_live_Find(tempstr() << "ConfigMap/" << cm);
        ind_beg(algo::Word_curs, pair, mark ? strptr(mark->claims) : strptr()) {
            strptr claim = Pathcomp(pair, "=LL");
            int code = kubex2::DeleteObj(cluster, "PersistentVolumeClaim", claim);
            vrfy(code == 200 || code == 202 || code == 404, tempstr() << "kubex2.delete_failed" << Keyval("claim", claim) << Keyval("code", code));
        }ind_end;
    } else if (act.act == "unmark") {
        int code = kubex2::DeleteObj(cluster, "ConfigMap", cm);
        vrfy(code == 200 || code == 202 || code == 404, tempstr() << "kubex2.delete_failed" << Keyval("configmap", cm) << Keyval("code", code));
    }
    if (act.act == "wipe" || act.act == "restart") {
        int code = kubex2::DeleteObj(cluster, "Pod", pod);
        vrfy(code == 200 || code == 202 || code == 404, tempstr() << "kubex2.delete_failed" << Keyval("pod", pod) << Keyval("code", code));
    }
}

// Read the replace view, decide (ReplacePlan), make the act it decided, and record each act
// but a wait as a Kubernetes Event on the X2Cluster.
void kubex2::step_Replace_decide(kubex2::FStep &step) {
    kubex2::FCluster &cluster = *_db.c_cluster;
    ReplaceView(cluster);
    act_RemoveAll();
    ReplacePlan(cluster, step.cond);
    ind_beg(_db_act_curs, act, _db) if (act.act != "wait") {
        kubex2::FX2node *node = NodeOfHost(act.host);
        vrfy(node, tempstr() << "kubex2.no_node" << Keyval("host", act.host));
        ReplaceAct(cluster, act, *node);
        PostEvent(cluster, "Normal", act.reason, act.message);
    }ind_end;
}

// -----------------------------------------------------------------------------

// Roll: a node pod that does not run its StatefulSet's latest template (a new
// spec.image.server included) is restarted, one at a time, lowest index
// first, and only when every other node is well: its pod Ready, x2 records it up, and
// each of its gateways answers.  When one node is unwell and it is a stale one, that one
// is restarted first: a restart is what fixes a template that broke it, or a silent
// gateway, and takes nothing more away.  Any other unwell node holds the roll.
// A pure function of the node view and the gw rows, into _db.act and the condition.
void kubex2::RollPlan(kubex2::FCluster &cluster, strptr cond) {
    int nstale = 0, nsick = 0;
    kubex2::FX2node *first = NULL, *sick = NULL;
    tempstr why;
    ind_beg(_db_x2node_curs, node, _db) {
        if (StaleQ(node)) {
            nstale++;
            first = first ? first : &node;
        }
        tempstr w(UnwellWhy(cluster, node));
        if (w != "") {
            nsick++;
            if (!sick) {
                sick = &node;
                why = w;
            }
        }
    }ind_end;
    if (!first) {
        SetCond(cond, true, "Current", "every node pod runs its latest template");
        return;
    }
    if (x2node_N() < 3) {
        tempstr m(tempstr() << nstale << " node pods run an old template; a roll keeps a majority only on three nodes or more: stop and start the cluster");
        PlanAct("block", NULL, "TooFewNodes", m);
        Stop(cond, false, "TooFewNodes", m);
        return;
    }
    if (nsick > 0) {
        if (nsick == 1 && StaleQ(*sick) && !sick->deleting) {
            first = sick;
        } else {
            tempstr m(tempstr() << nstale << " node pods to restart; waiting: " << why);
            if (nsick > 1) {
                m << " (" << nsick << " nodes unwell)";
            }
            PlanAct("wait", sick, "Waiting", m);
            Stop(cond, false, "Waiting", m);
            return;
        }
    }
    tempstr m(tempstr() << "restarted node-" << first->idx << "; " << (nstale - 1) << " more after it");
    PlanAct("restart", first, "Rolling", m);
    Stop(cond, false, "Rolling", m);
}

// Decide (RollPlan) and delete the pod it restarts: the node's stop request: x2sup hands
// its partitions to a peer and exits; the StatefulSet makes the pod again from the latest
// template.
void kubex2::step_Roll_decide(kubex2::FStep &step) {
    kubex2::FCluster &cluster = *_db.c_cluster;
    act_RemoveAll();
    RollPlan(cluster, step.cond);
    ind_beg(_db_act_curs, act, _db) if (act.act == "restart") {
        kubex2::FX2node *node = NodeOfHost(act.host);
        vrfy(node, tempstr() << "kubex2.no_node" << Keyval("host", act.host));
        int code = DeleteObj(cluster, "Pod", PodName(cluster, node->idx));
        vrfy(code == 200 || code == 202, tempstr() << "kubex2.delete_failed" << Keyval("pod", PodName(cluster, node->idx)) << Keyval("code", code));
    }ind_end;
}

// -----------------------------------------------------------------------------

// Whether the spec names an issuer or a user of one: only then do steps Oidc and Users
// read x2's issuers and users.
static bool OidcWantQ(kubex2::FCluster &cluster) {
    bool ret = oidc_N(cluster.spec) > 0;
    ind_beg(kubex2::Spec_users_curs, user, cluster.spec) {
        ret = ret || user.oidc != "";
    }ind_end;
    return ret;
}

// Oidc: the issuers of spec.oidc against the ones x2 holds (FDb.x2out).  COND is True,
// Kept when x2 holds every one, else False, Missing, naming the ones to create and the
// ones kept.  Decides only: step Oidc creates them.
void kubex2::OidcPlan(kubex2::FCluster &cluster, strptr cond) {
    tempstr kept;
    tempstr missing;
    ind_beg(kubex2::Spec_oidc_curs, oidc, cluster.spec) {
        vrfy(oidc.name != "", "kubex2.no_oidc_name  comment:\"spec.oidc[] needs a name\"");
        tempstr &list = X2HoldsQ("x2db.oidc", "oidc", oidc.name) ? kept : missing;
        list << (list != "" ? ", " : "") << oidc.name;
    }ind_end;
    if (missing == "") {
        SetCond(cond, true, "Kept", tempstr() << "kept: " << (kept != "" ? strptr(kept) : strptr("none")));
    } else {
        SetCond(cond, false, "Missing", tempstr() << "to create: " << missing << "; kept: " << (kept != "" ? strptr(kept) : strptr("none")));
    }
}

// Oidc: once every node is up, read x2's issuers and users (ListX2) and create each issuer
// of spec.oidc that x2 lacks; an issuer x2 holds is kept as it is.
void kubex2::step_Oidc_decide(kubex2::FStep &step) {
    kubex2::FCluster &cluster = *_db.c_cluster;
    tempstr why;
    if (!OidcWantQ(cluster)) {
        SetCond(step.cond, true, "None", "spec names no issuer and no user of one");
    } else if (NotUp(cluster, why, NULL)) {
        Stop(step.cond, false, "Waiting", tempstr() << "waiting: " << why);
    } else {
        ListX2(cluster);
        OidcPlan(cluster, step.cond);
        tempstr made;
        ind_beg(kubex2::Spec_oidc_curs, oidc, cluster.spec) if (!X2HoldsQ("x2db.oidc", "oidc", oidc.name)) {
            CreateOidc(cluster, oidc);
            made << (made != "" ? ", " : "") << oidc.name;
        }ind_end;
        if (made != "") {
            SetCond(step.cond, true, "Created", tempstr() << "created: " << made);
        }
    }
}

// -----------------------------------------------------------------------------

// Whether user USER of spec.users is missing: a user of an issuer when x2 lacks it
// (FDb.x2out, which step Oidc read this visit), any other when its Secret
// <cluster>-user-<name> does not exist.
static bool UserMissingQ(kubex2::FCluster &cluster, kubex2::User &user) {
    return user.oidc != "" ? !kubex2::X2HoldsQ("x2rest.User", "principal", user.name)
        : !kubex2::LiveGet(cluster, "Secret", tempstr() << cluster.name << "-user-" << user.name);
}

// Users: make the first missing user of spec.users (UserMissingQ), once every node is up.
// A Secret that exists is kept: nothing is minted again.
void kubex2::step_Users_decide(kubex2::FStep &step) {
    kubex2::FCluster &cluster = *_db.c_cluster;
    int nmissing = 0;
    kubex2::User *todo = NULL;
    ind_beg(kubex2::Spec_users_curs, user, cluster.spec) {
        vrfy(user.name != "", "kubex2.no_user_name  comment:\"spec.users[] needs a name\"");
        if (UserMissingQ(cluster, user)) {
            nmissing++;
            if (!todo) {
                todo = &user;
            }
        }
    }ind_end;
    if (!todo) {
        SetCond(step.cond, true, "Made", tempstr() << users_N(cluster.spec) << " users");
        return;
    }
    tempstr why;
    if (NotUp(cluster, why, NULL)) {
        Stop(step.cond, false, "Waiting", tempstr() << nmissing << " users to make; waiting: " << why);
        return;
    }
    MakeUser(cluster, *todo);
    Stop(step.cond, nmissing == 1, "Made", tempstr() << "made user " << todo->name << "; " << (nmissing - 1) << " more");
}

// -----------------------------------------------------------------------------

// Ready: every node pod Ready, x2 records every node up, and every gateway answers.
void kubex2::ReadyPlan(kubex2::FCluster &cluster, strptr cond) {
    tempstr why;
    tempstr silent(SilentList(0, true));
    if (NotUp(cluster, why, NULL)) {
        SetCond(cond, false, "NotReady", why);
    } else if (silent != "") {
        SetCond(cond, false, "GatewaySilent", silent);
    } else {
        SetCond(cond, true, "Ready", tempstr() << x2node_N() << " nodes up, " << gw_N() << " gateways answer");
    }
}
void kubex2::step_Ready_decide(kubex2::FStep &step) {
    ReadyPlan(*_db.c_cluster, step.cond);
}

// -----------------------------------------------------------------------------

// The cluster's phase, from the conditions: Blocked when a step refused, Genesis while the
// genesis was made, Rolling during a roll, Replacing during a replace, Ready when Ready,
// Degraded when a gateway is silent (over Starting and Rolling: a silent gateway holds a
// roll), else Pending before a plan and Starting after it.
tempstr kubex2::Phase() {
    tempstr ret("Starting");
    bool planned = false;
    bool degraded = false;
    ind_beg(kubex2::Status_conditions_curs, c, kubex2::_db.status) {
        strptr r = c.reason;
        if (c.type == "Planned" && c.status == "True") {
            planned = true;
        }
        if (r == "PlanRefused" || r == "HalfWritten" || r == "OrphanClaim"
            || r == "ApplyFailed" || r == "TooFewNodes" || r == "Blocked" || r == "Error") {
            return tempstr("Blocked");
        }
        if (c.type == "Genesis" && r == "Made" && c.lastTransitionTime == Now()) {
            ret = "Genesis";
        }
        if (c.type == "Rolled" && (r == "Rolling" || r == "Waiting")) {
            ret = "Rolling";
        }
        if (c.type == "Replaced" && r == "Replacing") {
            ret = "Replacing";
        }
        if (c.type == "Gateways" && r == "Silent") {
            degraded = true;
        }
        if (c.type == "Ready" && c.status == "True" && ret == "Starting") {
            ret = "Ready";
        }
    }ind_end;
    if (degraded && (ret == "Starting" || ret == "Rolling")) {
        ret = "Degraded";
    }
    return planned ? ret : tempstr("Pending");
}

// -----------------------------------------------------------------------------

// The largest rank of a kubex2db.step row: the ranks are sparse, so a walk in rank order
// goes up to it, never up to step_N().
static u32 MaxStepRank() {
    u32 ret = 0;
    ind_beg(kubex2::_db_step_curs, step, kubex2::_db) {
        ret = u32_Max(ret, step.rank);
    }ind_end;
    return ret;
}

// Visit CLUSTER: read its view, run the steps in rank order until one stops the visit,
// carry the conditions of the steps that did not run from the last status, and write the
// status when it changed.
void kubex2::Visit(kubex2::FCluster &cluster) {
    _db.c_cluster = &cluster;
    _db.stop = false;
    _db.x2seen = false;
    _db.x2out = "";
    kubex2::Status_Init(_db.status);
    _db.status.fsid = cluster.status.fsid;
    _db.status.image = cluster.status.image;
    _db.status.observedGeneration = cluster.generation;
    ClearLive();
    ClearObj();
    x2node_RemoveAll();
    gw_RemoveAll();
    act_RemoveAll();
    try {
        LiveGet(cluster, "Secret", tempstr() << cluster.name << "-genesis");
        LiveList(cluster, "StatefulSet", "");
        LiveList(cluster, "Pod", "%2Capp.kubernetes.io%2Fcomponent%3Dnode");
    } catch (algo_lib::ErrorX &x) {
        SetCond("Ready", false, "ApiError", x.str);
        _db.stop = true;
    }
    // a cluster being deleted runs no step: Kubernetes deletes the objects it owns
    _db.stop = _db.stop || cluster.deleting;
    u32 maxrank = MaxStepRank();
    for (u32 rank = 1; !_db.stop && rank <= maxrank; rank++) {
        ind_beg(_db_step_curs, step, _db) if (step.rank == rank && !_db.stop) {
            try {
                step.decide(step);
            } catch (algo_lib::ErrorX &x) {
                Stop(step.cond, false, "Error", x.str);
                prerr("kubex2.step_error" << Keyval("cluster", cluster.cluster) << Keyval("step", step.step) << Keyval("err", x.str));
            }
        }ind_end;
    }
    // Ready reports what this visit's x2diag saw even when an earlier step stopped the visit
    bool judged = false;
    ind_beg(_db_gw_curs, gw, _db) {
        judged |= gw.state != "";
    }ind_end;
    if (_db.stop && judged) {
        ReadyPlan(cluster, "Ready");
    }
    // the conditions in step order; those of the steps that did not run stand as they stood
    kubex2::Status conds;
    for (u32 rank = 1; rank <= maxrank; rank++) {
        ind_beg(_db_step_curs, step, _db) if (step.rank == rank) {
            bool have = false;
            ind_beg(kubex2::Status_conditions_curs, c, _db.status) if (c.type == step.cond) {
                conditions_Alloc(conds) = c;
                have = true;
            }ind_end;
            ind_beg(kubex2::Status_conditions_curs, old, cluster.status) if (!have && old.type == step.cond) {
                conditions_Alloc(conds) = old;
            }ind_end;
        }ind_end;
    }
    conditions_Setary(_db.status, conds);
    ind_beg(_db_x2node_curs, node, _db) {
        kubex2::Nodestat &ns = nodes_Alloc(_db.status);
        ns.index = node.idx;
        ns.host = node.host;
        ns.ready = node.pod && node.ready && !node.deleting;
        ns.x2state = node.x2state;
        ns.current = node.current;
        ns.replaced = node.replaced;
        // the gateways as this visit's x2diag judged them; as they stood when it did not run
        ind_beg(_db_gw_curs, gw, _db) if (gw.idx == node.idx && gw.state != "") {
            kubex2::Gwstat &gs = gateways_Alloc(ns);
            gs.gw = gw.gw;
            gs.state = gw.state;
            gs.since = gw.since;
        }ind_end;
        // the gateways and the last replace as they stood, when this visit did not read them
        ind_beg(kubex2::Status_nodes_curs, old, cluster.status) if (old.index == node.idx) {
            if (gateways_N(ns) == 0) {
                gateways_Setary(ns, old);
            }
            if (ns.replaced == "") {
                ns.replaced = old.replaced;
            }
        }ind_end;
    }ind_end;
    if (x2node_N() == 0) {
        nodes_Setary(_db.status, cluster.status);
    }
    _db.status.phase = Phase();
    lib_json::FNode &a = lib_json::NewObjectNode(NULL);
    lib_json::FNode &b = lib_json::NewObjectNode(NULL);
    kubex2::Status_FmtJson(_db.status, &lib_json::NewFieldNode(&a, "s"));
    kubex2::Status_FmtJson(cluster.status, &lib_json::NewFieldNode(&b, "s"));
    tempstr have(lib_json::JsonSerializeDelete(b));
    tempstr want(lib_json::JsonSerializeDelete(a));
    if (have != want) {
        if (PatchStatus(cluster, _db.status) == 200) {
            cluster.status = _db.status;
        }
    }
    prlog("kubex2.visit" << Keyval("cluster", cluster.cluster) << Keyval("phase", _db.status.phase)
          << Keyval("fsid", _db.status.fsid));
    _db.c_cluster = NULL;
}
